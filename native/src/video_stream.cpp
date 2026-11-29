#include "video_stream.h"

#include <cmath>
#include <cstring>

#include <vrs/Compressor.h>

#include "clock.h"

#if defined(ML2REC_ANDROID_PIPELINE)
#include "android/video_pipeline.h"
#else
namespace ml2rec {
// Host builds have no encoder or camera; only pre-encoded frames are accepted.
class VideoPipeline {};
}  // namespace ml2rec
#endif

namespace ml2rec {

using vrs::Record;

namespace {

// H.265 type of the first NAL unit after an Annex-B start code, or -1.
int firstNalType(const uint8_t* d, size_t n) {
  for (size_t i = 0; i + 3 < n; ++i) {
    if (d[i] == 0 && d[i + 1] == 0 && (d[i + 2] == 1 || (d[i + 2] == 0 && d[i + 3] == 1))) {
      const size_t h = d[i + 2] == 1 ? i + 3 : i + 4;
      if (h >= n) {
        return -1;
      }
      return (d[h] >> 1) & 0x3f;
    }
  }
  return -1;
}

// The encoder's target when the caller gives no bitrate.
// 10 Mb/s at 1440x1080 and 30 fps, scaled with the pixel rate.
constexpr double kDefaultBitsPerPixel = 10e6 / (1440.0 * 1080.0 * 30.0);

const char* sourceName(uint32_t source) {
  switch (source) {
    case ML2REC_SOURCE_BUFFER:
      return "mlcamera_native_callback";
    case ML2REC_SOURCE_CAMERA2:
      return "camera2_surface";
    default:
      return "encoded_by_caller";
  }
}

}  // namespace

VideoStream::VideoStream(const ml2rec_video_config& config, BacklogFn backlog)
    : StreamBase(vrs::RecordableTypeId::RgbCameraRecordableClass,
                 config.kind == ML2REC_VIDEO_RGB_MR ? "magicleap2/rgb_mr" : "magicleap2/rgb_cv",
                 config.label != nullptr ? config.label
                 : config.kind == ML2REC_VIDEO_RGB_MR ? "rgb_mr" : "rgb_cv"),
      cfg_(config),
      source_(config.source),
      twinDir_(config.twin_dir != nullptr ? config.twin_dir : ""),
      backlog_(std::move(backlog)) {
  cfg_.label = nullptr;
  cfg_.twin_dir = nullptr;
  if (cfg_.bitrate_bps == 0 && source_ != ML2REC_SOURCE_ENCODED) {
    cfg_.bitrate_bps = static_cast<uint32_t>(
        std::llround(static_cast<double>(cfg_.width) * cfg_.height * cfg_.fps * kDefaultBitsPerPixel));
  }
  setCompression(vrs::CompressionPreset::None);  // already compressed
  setTag("capture_source", sourceName(source_));
  setTag("timestamp_meaning", "CLOCK_MONOTONIC; capture_time_source says what moment");
  // ML2 reports the timestamp source UNKNOWN: Camera2 promises no comparable clock.
  setTag("raw_time_clock", source_ == ML2REC_SOURCE_CAMERA2
                               ? "Camera2 SENSOR_TIMESTAMP, source UNKNOWN"
                           : source_ == ML2REC_SOURCE_BUFFER ? "MLTime"
                                                             : "given by the caller");
  setTag("pose_frame", "T_mlworld_camera from MLCVCameraGetFramePose (ML perception world)");
  setTag("intrinsics_order", "ML2 order: width, height, fx, fy, cx, cy, fov_deg, k1, k2, p1, p2, k3");
  addRecordFormat(Record::Type::CONFIGURATION, layout::ImageConfig::kVersion,
                  config_.getContentBlock(), {&config_});
  addRecordFormat(Record::Type::DATA, layout::ImageData::kVersion,
                  data_.getContentBlock() + vrs::ContentBlock(vrs::ImageFormat::VIDEO), {&data_});
}

VideoStream::~VideoStream() { stop(); }

const Record* VideoStream::createConfigurationRecord() {
  config_.deviceType.stage("MagicLeap2");
  config_.camera2Id.set(camera2Id(cfg_.kind));
  config_.nominalRateHz.set(cfg_.fps);
  config_.imageWidth.set(cfg_.width);
  config_.imageHeight.set(cfg_.height);
  // The format a decoder produces for this stream.
  config_.pixelFormat.set(static_cast<uint32_t>(vrs::PixelFormat::RGB8));
  config_.videoCodecName.stage("H.265");
  config_.encoderName.stage(encoderName_);
  config_.captureSource.stage(sourceName(source_));
  config_.bitrateBps.set(cfg_.bitrate_bps);
  config_.description.stage(cfg_.kind == ML2REC_VIDEO_RGB_MR ? "mixed reality composite"
                                                             : "RGB camera, CV stream");
  return createRecord(configTimeS_, Record::Type::CONFIGURATION, layout::ImageConfig::kVersion,
                      vrs::DataSource(config_));
}

int VideoStream::start() {
  StreamBase::start();
#if defined(ML2REC_ANDROID_PIPELINE)
  if (source_ == ML2REC_SOURCE_BUFFER || source_ == ML2REC_SOURCE_CAMERA2) {
    pipeline_ = std::make_unique<VideoPipeline>(*this);
    const int status = pipeline_->start();
    if (status != ML2REC_OK) {
      fail();
      pipeline_.reset();
      return status;
    }
  }
#else
  if (source_ != ML2REC_SOURCE_ENCODED) {
    fail();
    return ML2REC_ERR_UNSUPPORTED;
  }
#endif
  return ML2REC_OK;
}

void VideoStream::stop() {
#if defined(ML2REC_ANDROID_PIPELINE)
  {
    std::lock_guard<std::mutex> lock(submitMutex_);
    if (pipeline_) {
      pipeline_->stop();
      pipeline_.reset();
    }
  }
#endif
  StreamBase::stop();
}

int VideoStream::submitFrame(const ml2rec_image_frame& frame) {
#if defined(ML2REC_ANDROID_PIPELINE)
  // Only a stop holds this: the frame is too late, and the camera thread must not wait.
  std::unique_lock<std::mutex> lock(submitMutex_, std::try_to_lock);
  if (lock.owns_lock() && pipeline_ && source_ == ML2REC_SOURCE_BUFFER) {
    return pipeline_->submitFrame(frame);
  }
#endif
  return ML2REC_ERR_STATE;
}

void VideoStream::setCodecConfig(const uint8_t* data, size_t size) {
  codecConfig_.assign(data, data + size);
}

bool VideoStream::startsWithParameterSets(const uint8_t* data, size_t size) const {
  return firstNalType(data, size) == 32;  // VPS
}

void VideoStream::encodedFrameLost() {
  keyFrameTimeS_ = -1;
  if (syncRequested_) {
    return;  // once per loss: if that keyframe is lost too, the next regular one ends the gap
  }
  syncRequested_ = true;
#if defined(ML2REC_ANDROID_PIPELINE)
  if (pipeline_) {
    pipeline_->requestSync();
  }
#endif
}

int VideoStream::dropEncoded(int status) {
  counters_.framesDropped++;
  encodedFrameLost();
  return status;
}

int VideoStream::writeEncoded(const uint8_t* data, size_t size, bool keyframe, int64_t ptsUs,
                              const FrameMeta& meta) {
  if (data == nullptr || size == 0 || meta.captureTNs == 0) {
    return dropEncoded(ML2REC_ERR_INVALID_ARG);
  }
  const double tS = nsToSeconds(meta.captureTNs);
  if (!keyframe && keyFrameTimeS_ < 0) {
    counters_.framesDropped++;
    return ML2REC_OK;
  }
  // A frame older than the last one would reorder the stream.
  if (beforeStart(meta.captureTNs) || ptsUs <= lastPtsUs_ ||
      (backlog_ && backlog_() > kMaxWriterBacklogBytes)) {
    return dropEncoded(ML2REC_OK);
  }
  lastPtsUs_ = ptsUs;
  if (keyframe) {
    keyFrameTimeS_ = tS;
    keyFrameIndex_ = 0;
    syncRequested_ = false;
  } else {
    ++keyFrameIndex_;
  }
  data_.captureTimestampNs.set(meta.captureTNs);
  data_.captureTimeSource.set(static_cast<uint8_t>(meta.captureTimeSource));
  data_.captureMlTimeNs.set(meta.captureMlTimeNs);
  data_.rawCaptureTimestampNs.set(meta.rawTimeNs);
  data_.arrivalTimestampNs.set(meta.arrivalTNs);
  data_.writeTimestampNs.set(monotonicNs());
  data_.frameNumber.set(meta.frameNumber);
  data_.exposureDurationS.set(meta.exposureS);
  data_.gain.set(meta.gain);
  data_.keyFrameTimestamp.set(keyFrameTimeS_);
  data_.keyFrameIndex.set(keyFrameIndex_);
  data_.encoderPtsUs.set(ptsUs);
  data_.intrinsicsValid.set(meta.intrinsicsValid);
  data_.intrinsicsImageSizePx.set(vrs::Point2Df(meta.intrinsics[0], meta.intrinsics[1]));
  data_.focalLengthPx.set(vrs::Point2Df(meta.intrinsics[2], meta.intrinsics[3]));
  data_.principalPointPx.set(vrs::Point2Df(meta.intrinsics[4], meta.intrinsics[5]));
  data_.fieldOfViewDeg.set(meta.intrinsics[6]);
  data_.distortionK1K2P1P2K3.set(&meta.intrinsics[7], 5);
  data_.poseValid.set(meta.poseValid);
  data_.tMlworldCameraTxyz.set(
      vrs::Point3Df(meta.position.x, meta.position.y, meta.position.z));
  data_.tMlworldCameraQxyzw.set(vrs::Point4Df(meta.orientation.x, meta.orientation.y,
                                              meta.orientation.z, meta.orientation.w));
  if (keyframe && !codecConfig_.empty() && !startsWithParameterSets(data, size)) {
    createRecord(tS, Record::Type::DATA, layout::ImageData::kVersion,
                 vrs::DataSource(data_, vrs::DataSourceChunk(codecConfig_.data(), codecConfig_.size()),
                                 vrs::DataSourceChunk(data, size)));
    counters_.bytesWritten += codecConfig_.size();
  } else {
    createRecord(tS, Record::Type::DATA, layout::ImageData::kVersion,
                 vrs::DataSource(data_, vrs::DataSourceChunk(data, size)));
  }
  counters_.framesWritten++;
  counters_.bytesWritten += size;
  counters_.lastTNs = meta.captureTNs;
  return ML2REC_OK;
}

}  // namespace ml2rec
