#include "video_stream.h"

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

// Type of the first NAL unit after an Annex-B start code, or -1.
int firstNalType(const uint8_t* d, size_t n, bool hevc) {
  for (size_t i = 0; i + 3 < n; ++i) {
    if (d[i] == 0 && d[i + 1] == 0 && (d[i + 2] == 1 || (d[i + 2] == 0 && d[i + 3] == 1))) {
      const size_t h = d[i + 2] == 1 ? i + 3 : i + 4;
      if (h >= n) {
        return -1;
      }
      return hevc ? (d[h] >> 1) & 0x3f : d[h] & 0x1f;
    }
  }
  return -1;
}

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
      codec_(config.codec == ML2REC_CODEC_H264 ? ML2REC_CODEC_H264 : ML2REC_CODEC_H265),
      twinDir_(config.twin_dir != nullptr ? config.twin_dir : ""),
      backlog_(std::move(backlog)) {
  cfg_.label = nullptr;
  cfg_.twin_dir = nullptr;
  setCompression(vrs::CompressionPreset::None);  // already compressed
  setTag("capture_source", sourceName(source_));
  setTag("timestamp_meaning", source_ == ML2REC_SOURCE_CAMERA2
                                  ? "centre of exposure (Camera2 vendor tag), CLOCK_MONOTONIC"
                                  : "MLCamera VCam timestamp, CLOCK_MONOTONIC");
  setTag("raw_time_clock", source_ == ML2REC_SOURCE_CAMERA2 ? "camera2_sensor_timestamp"
                                                             : "mltime");
  setTag("pose_frame", "T_world_camera from MLCVCameraGetFramePose (ML perception world)");
  setTag("intrinsics_order", "ML2 order: width, height, fx, fy, cx, cy, fov_deg, k1, k2, p1, p2, k3");
  addRecordFormat(Record::Type::CONFIGURATION, layout::ImageConfig::kVersion,
                  config_.getContentBlock(), {&config_});
  addRecordFormat(Record::Type::DATA, layout::ImageData::kVersion,
                  data_.getContentBlock() + vrs::ContentBlock(vrs::ImageFormat::VIDEO), {&data_});
}

VideoStream::~VideoStream() { stop(); }

const Record* VideoStream::createConfigurationRecord() {
  config_.deviceType.stage("MagicLeap2");
  config_.cameraId.set(cfg_.kind == ML2REC_VIDEO_RGB_MR ? 3 : 1);
  config_.streamType.set(cfg_.kind);
  config_.streamIndex.set(getRecordableInstanceId());
  config_.sensorModel.stage("magicleap2_rgb");
  config_.nominalRateHz.set(cfg_.fps);
  config_.imageWidth.set(cfg_.width);
  config_.imageHeight.set(cfg_.height);
  config_.imageStride.set(0);
  config_.imageStride2.set(0);
  // The format a decoder produces for this stream.
  config_.pixelFormat.set(static_cast<uint32_t>(vrs::PixelFormat::RGB8));
  config_.description.stage(cfg_.kind == ML2REC_VIDEO_RGB_MR ? "mixed reality composite"
                                                             : "RGB camera, CV stream");
  config_.videoCodecName.stage(isHevc() ? "H.265" : "H.264");
  config_.encoderName.stage(encoderName_);
  config_.captureSource.stage(sourceName(source_));
  config_.bitrateBps.set(cfg_.bitrate_bps);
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
      counters_.state = 2;
      pipeline_.reset();
      return status;
    }
  }
#else
  if (source_ != ML2REC_SOURCE_ENCODED) {
    counters_.state = 2;
    return ML2REC_ERR_UNSUPPORTED;
  }
#endif
  return ML2REC_OK;
}

void VideoStream::stop() {
#if defined(ML2REC_ANDROID_PIPELINE)
  if (pipeline_) {
    pipeline_->stop();
    pipeline_.reset();
  }
#endif
  StreamBase::stop();
}

int VideoStream::submitFrame(const ml2rec_image_frame& frame) {
#if defined(ML2REC_ANDROID_PIPELINE)
  if (pipeline_ && source_ == ML2REC_SOURCE_BUFFER) {
    return pipeline_->submitFrame(frame);
  }
#endif
  return ML2REC_ERR_STATE;
}

void VideoStream::setCodecConfig(const uint8_t* data, size_t size) {
  codecConfig_.assign(data, data + size);
}

bool VideoStream::startsWithParameterSets(const uint8_t* data, size_t size) const {
  const int type = firstNalType(data, size, isHevc());
  return isHevc() ? type == 32 /* VPS */ : type == 7 /* SPS */;
}

int VideoStream::writeEncoded(const uint8_t* data, size_t size, bool keyframe, int64_t ptsUs,
                              const FrameMeta& meta) {
  if (data == nullptr || size == 0 || meta.captureTNs == 0) {
    counters_.framesDropped++;
    return ML2REC_ERR_INVALID_ARG;
  }
  const double tS = nsToSeconds(meta.captureTNs);
  // Until the first keyframe nothing can be decoded; a frame older than the last one would
  // reorder the stream. Both are dropped and counted.
  if ((!keyframe && keyFrameTimeS_ < 0) || ptsUs <= lastPtsUs_) {
    counters_.framesDropped++;
    return ML2REC_OK;
  }
  if (backlog_ && backlog_() > kMaxWriterBacklogBytes) {
    counters_.framesDropped++;
    if (keyframe) {
      keyFrameTimeS_ = -1;  // the next frames depend on this one; wait for a new keyframe
    }
    return ML2REC_OK;
  }
  lastPtsUs_ = ptsUs;
  if (keyframe) {
    keyFrameTimeS_ = tS;
    keyFrameIndex_ = 0;
  } else {
    ++keyFrameIndex_;
  }
  data_.groupId.set(0);
  data_.groupMask.set(0);
  data_.streamIndexMask.set(0);
  data_.frameNumber.set(meta.frameNumber);
  data_.frameTag.set(0);
  data_.exposureDuration.set(meta.exposureS);
  data_.gain.set(meta.gain);
  data_.readoutDuration.set(layout::kNaN);
  data_.captureTimestampNs.set(meta.captureTNs);
  data_.captureTimestampInProcessingClockDomainNs.set(meta.captureTNs);
  data_.arrivalTimestampNs.set(meta.arrivalTNs);
  data_.processingStartTimestampNs.set(monotonicNs());
  data_.temperature.set(layout::kNaN);
  data_.keyFrameTimestamp.set(keyFrameTimeS_);
  data_.keyFrameIndex.set(keyFrameIndex_);
  data_.rawCaptureTimestampNs.set(meta.rawTimeNs);
  data_.encoderPtsUs.set(ptsUs);
  data_.intrinsicsValid.set(meta.intrinsicsValid);
  data_.intrinsicsImageSizePx.set(vrs::Point2Df(meta.intrinsics[0], meta.intrinsics[1]));
  data_.focalLengthPx.set(vrs::Point2Df(meta.intrinsics[2], meta.intrinsics[3]));
  data_.principalPointPx.set(vrs::Point2Df(meta.intrinsics[4], meta.intrinsics[5]));
  data_.fieldOfViewDeg.set(meta.intrinsics[6]);
  data_.distortionK1K2P1P2K3.set(&meta.intrinsics[7], 5);
  data_.poseValid.set(meta.poseValid);
  data_.tWorldCameraTxyz.set(
      vrs::Point3Df(meta.position.x, meta.position.y, meta.position.z));
  data_.tWorldCameraQxyzw.set(vrs::Point4Df(meta.orientation.x, meta.orientation.y,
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
