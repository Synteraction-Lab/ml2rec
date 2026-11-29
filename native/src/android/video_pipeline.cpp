#include "android/video_pipeline.h"

#include <android/log.h>
#include <android/native_window.h>
#include <media/NdkMediaCodec.h>
#include <media/NdkMediaFormat.h>
#include <sys/stat.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "android/camera2_source.h"
#include "android/ml_perception.h"
#include "clock.h"
#include "hevc_sps.h"
#include "thread_name.h"

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "ml2rec", __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, "ml2rec", __VA_ARGS__)

namespace ml2rec {
namespace {

constexpr int32_t kColorFormatYuv420SemiPlanar = 21;  // NV12
constexpr int32_t kColorFormatSurface = 0x7F000789;
constexpr uint32_t kBufferFlagKeyFrame = 1;
constexpr int32_t kBitrateModeVbr = 1;
// A Camera2 capture result can arrive after its encoded frame; wait this long for it.
constexpr std::chrono::milliseconds kCaptureResultWait{200};

// Copies a YUV_420_888 or NV12 frame into an NV12 buffer with the given stride and slice height.
void copyToNv12(const uint8_t* const planes[3], const uint32_t rowStride[3],
                const uint32_t pixelStride[3], uint32_t width, uint32_t height, uint8_t* dst,
                uint32_t dstStride, uint32_t dstSliceHeight, uint32_t pixelFormat) {
  for (uint32_t y = 0; y < height; ++y) {
    std::memcpy(dst + y * dstStride, planes[0] + y * rowStride[0], width);
  }
  uint8_t* uv = dst + dstStride * dstSliceHeight;
  const uint32_t chromaRows = height / 2;
  if (pixelFormat == ML2REC_PIXEL_NV12 ||
      (pixelStride[1] == 2 && planes[2] == planes[1] + 1)) {
    // Already interleaved U,V: copy rows.
    for (uint32_t y = 0; y < chromaRows; ++y) {
      std::memcpy(uv + y * dstStride, planes[1] + y * rowStride[1], width);
    }
    return;
  }
  for (uint32_t y = 0; y < chromaRows; ++y) {
    const uint8_t* u = planes[1] + y * rowStride[1];
    const uint8_t* v = planes[2] + y * rowStride[2];
    uint8_t* out = uv + y * dstStride;
    for (uint32_t x = 0; x < width / 2; ++x) {
      out[2 * x] = u[x * pixelStride[1]];
      out[2 * x + 1] = v[x * pixelStride[2]];
    }
  }
}

int64_t toMonotonic(int64_t raw, uint32_t source) {
  switch (source) {
    case ML2REC_TIME_MLTIME:
      return MlPerception::get().mlTimeToMonotonicNs(raw);
    case ML2REC_TIME_BOOTTIME:
      return raw - (boottimeNs() - monotonicNs());
    default:
      return raw;
  }
}

}  // namespace

// ---- TwinWriter -------------------------------------------------------------------------------

TwinWriter::TwinWriter(std::string dir, uint32_t width, uint32_t height)
    : dir_(std::move(dir)), width_(width), height_(height), slots_(3) {
  mkdir(dir_.c_str(), 0775);
  for (Slot& s : slots_) {
    s.nv12.resize(static_cast<size_t>(width) * height * 3 / 2);
  }
  thread_ = std::thread([this] { run(); });
}

TwinWriter::~TwinWriter() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    running_ = false;
  }
  cv_.notify_all();
  thread_.join();
}

void TwinWriter::offer(const uint8_t* const planes[3], const uint32_t rowStride[3],
                       const uint32_t pixelStride[3], int64_t rawTimeNs) {
  Slot* free = nullptr;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    for (Slot& s : slots_) {
      if (!s.full) {
        free = &s;
        break;
      }
    }
  }
  if (free == nullptr) {
    dropped_++;
    return;
  }
  copyToNv12(planes, rowStride, pixelStride, width_, height_, free->nv12.data(), width_, height_,
             ML2REC_PIXEL_YUV_420_888);
  {
    std::lock_guard<std::mutex> lock(mutex_);
    free->rawTimeNs = rawTimeNs;
    free->full = true;
  }
  cv_.notify_one();
}

void TwinWriter::run() {
  nameThread("ml2rec-twin");
  std::unique_lock<std::mutex> lock(mutex_);
  while (true) {
    Slot* full = nullptr;
    cv_.wait(lock, [&] {
      for (Slot& s : slots_) {
        if (s.full) {
          full = &s;
          return true;
        }
      }
      return !running_;
    });
    if (full == nullptr) {
      return;
    }
    lock.unlock();
    char name[512];
    std::snprintf(name, sizeof(name), "%s/%lld_%ux%u.nv12", dir_.c_str(),
                  static_cast<long long>(full->rawTimeNs), width_, height_);
    if (FILE* f = std::fopen(name, "wb")) {
      std::fwrite(full->nv12.data(), 1, full->nv12.size(), f);
      std::fclose(f);
      written_++;
    }
    lock.lock();
    full->full = false;
  }
}

// ---- VideoPipeline ----------------------------------------------------------------------------

VideoPipeline::VideoPipeline(VideoStream& stream)
    : stream_(stream), cfg_(stream.config()), matcher_(stream.counters()) {}

VideoPipeline::~VideoPipeline() { stop(); }

int VideoPipeline::start() {
  const char* mime = "video/hevc";
  codec_ = AMediaCodec_createEncoderByType(mime);
  if (codec_ == nullptr) {
    LOGW("no encoder for %s", mime);
    return ML2REC_ERR_DEVICE;
  }
  char* name = nullptr;
  if (AMediaCodec_getName(codec_, &name) == AMEDIA_OK && name != nullptr) {
    stream_.setEncoderName(name);
    LOGI("%s encoder: %s", stream_.label().c_str(), name);
    AMediaCodec_releaseName(codec_, name);
  }
  const bool camera2 = stream_.source() == ML2REC_SOURCE_CAMERA2;
  const float fps = cfg_.fps;
  AMediaFormat* format = AMediaFormat_new();
  AMediaFormat_setString(format, AMEDIAFORMAT_KEY_MIME, mime);
  AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_WIDTH, static_cast<int32_t>(cfg_.width));
  AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_HEIGHT, static_cast<int32_t>(cfg_.height));
  AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_COLOR_FORMAT,
                        camera2 ? kColorFormatSurface : kColorFormatYuv420SemiPlanar);
  AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_BIT_RATE, static_cast<int32_t>(cfg_.bitrate_bps));
  AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_BITRATE_MODE, kBitrateModeVbr);
  AMediaFormat_setFloat(format, AMEDIAFORMAT_KEY_FRAME_RATE, fps);
  const float keyIntervalS =
      cfg_.keyframe_interval_frames > 0 ? cfg_.keyframe_interval_frames / fps : 1.0f;
  AMediaFormat_setFloat(format, AMEDIAFORMAT_KEY_I_FRAME_INTERVAL, keyIntervalS);
  AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_PRIORITY, 0);  // real time
  // B-frames would make output order differ from capture order.
  AMediaFormat_setInt32(format, "max-bframes", 0);
  // So every keyframe decodes on its own; the stream prepends them itself if this is ignored.
  AMediaFormat_setInt32(format, "prepend-sps-pps-to-idr-frames", 1);
  media_status_t st =
      AMediaCodec_configure(codec_, format, nullptr, nullptr, AMEDIACODEC_CONFIGURE_FLAG_ENCODE);
  AMediaFormat_delete(format);
  if (st != AMEDIA_OK) {
    LOGW("encoder configure failed: %d", st);
    AMediaCodec_delete(codec_);
    codec_ = nullptr;
    return ML2REC_ERR_DEVICE;
  }
  if (camera2 && AMediaCodec_createInputSurface(codec_, &inputSurface_) != AMEDIA_OK) {
    LOGW("encoder input surface failed");
    AMediaCodec_delete(codec_);
    codec_ = nullptr;
    return ML2REC_ERR_DEVICE;
  }
  if (AMediaCodec_start(codec_) != AMEDIA_OK) {
    LOGW("encoder start failed");
    AMediaCodec_delete(codec_);
    codec_ = nullptr;
    return ML2REC_ERR_DEVICE;
  }
  if (!camera2) {
    AMediaFormat* in = AMediaCodec_getInputFormat(codec_);
    if (in != nullptr) {
      AMediaFormat_getInt32(in, AMEDIAFORMAT_KEY_STRIDE, &inputStride_);
      AMediaFormat_getInt32(in, AMEDIAFORMAT_KEY_SLICE_HEIGHT, &inputSliceHeight_);
      AMediaFormat_delete(in);
    }
    if (inputStride_ < static_cast<int32_t>(cfg_.width)) inputStride_ = cfg_.width;
    if (inputSliceHeight_ < static_cast<int32_t>(cfg_.height)) inputSliceHeight_ = cfg_.height;
  }
  if (cfg_.twin_every_n > 0 && !stream_.twinDir().empty()) {
    twin_ = std::make_unique<TwinWriter>(stream_.twinDir(), cfg_.width, cfg_.height);
  }
  running_ = true;
  inputEnded_ = false;
  drainThread_ = std::thread([this] { drain(); });
  requestSync();
  if (camera2) {
    // Opening a camera takes most of a second, and the caller is Unity's main thread.
    cameraStart_ = std::thread([this] { startCamera(); });
  }
  return ML2REC_OK;
}

void VideoPipeline::startCamera() {
  nameThread("ml2rec-camera");
  camera_ = std::make_unique<Camera2Source>(*this, cfg_);
  if (camera_->start(inputSurface_, cfg_.twin_every_n > 0) != ML2REC_OK) {
    stream_.fail();
  }
}

void VideoPipeline::requestSync() {
  AMediaFormat* p = AMediaFormat_new();
  AMediaFormat_setInt32(p, "request-sync", 0);
  AMediaCodec_setParameters(codec_, p);
  AMediaFormat_delete(p);
}

void VideoPipeline::stop() {
  if (cameraStart_.joinable()) {
    cameraStart_.join();
  }
  if (camera_) {
    camera_->stop();
    camera_.reset();
  }
  if (codec_ != nullptr && running_) {
    // End the input and let the drain thread write everything up to end-of-stream.
    if (inputSurface_ != nullptr) {
      AMediaCodec_signalEndOfInputStream(codec_);
    } else {
      for (int attempt = 0; attempt < 100; ++attempt) {
        const ssize_t idx = AMediaCodec_dequeueInputBuffer(codec_, 10000);
        if (idx >= 0) {
          AMediaCodec_queueInputBuffer(codec_, idx, 0, 0, 0, AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM);
        }
        if (idx != AMEDIACODEC_INFO_TRY_AGAIN_LATER) {
          break;
        }
      }
    }
    inputEnded_ = true;
  }
  if (drainThread_.joinable()) {
    drainThread_.join();
  }
  matcher_.finish();  // frames that arrived after the drain thread had ended
  running_ = false;
  if (codec_ != nullptr) {
    AMediaCodec_stop(codec_);
    AMediaCodec_delete(codec_);
    codec_ = nullptr;
  }
  if (inputSurface_ != nullptr) {
    ANativeWindow_release(inputSurface_);
    inputSurface_ = nullptr;
  }
  twin_.reset();
}

int VideoPipeline::submitFrame(const ml2rec_image_frame& f) {
  StreamCounters& c = stream_.counters();
  c.framesIn++;
  if (codec_ == nullptr || inputEnded_ || encoderFailed_ || f.width != cfg_.width || f.height != cfg_.height) {
    c.framesDropped++;
    return ML2REC_ERR_STATE;
  }
  FrameMeta meta;
  meta.rawTimeNs = f.raw_capture_time_ns;
  meta.arrivalTNs = monotonicNs();
  meta.captureTNs = toMonotonic(f.raw_capture_time_ns, f.time_source);
  int64_t mlTime = f.raw_capture_time_ns;
  // The Unity SDK documents VCamTimestamp in microseconds, the C API as MLTime (ns). Take the
  // reading that lands within 2 s of now, and log which one it was once.
  if (f.time_source == ML2REC_TIME_MLTIME &&
      std::llabs(meta.arrivalTNs - meta.captureTNs) > 2000000000LL) {
    const int64_t asNs = toMonotonic(f.raw_capture_time_ns * 1000, f.time_source);
    if (asNs != 0 && std::llabs(meta.arrivalTNs - asNs) < 2000000000LL) {
      meta.captureTNs = asNs;
      mlTime = f.raw_capture_time_ns * 1000;
      if (!loggedMicroseconds_) {
        LOGI("%s: VCamTimestamp is in microseconds", stream_.label().c_str());
        loggedMicroseconds_ = true;
      }
    }
  }
  if (f.time_source == ML2REC_TIME_MLTIME) {
    meta.captureTimeSource = layout::CaptureTimeSource::kVCamTimestamp;
    meta.captureMlTimeNs = mlTime;
  }
  meta.frameNumber = f.frame_number;
  meta.exposureS = f.exposure_s;
  meta.gain = f.gain;
  meta.intrinsicsValid = f.intrinsics_valid != 0;
  std::memcpy(meta.intrinsics, f.intrinsics, sizeof(meta.intrinsics));
  if (f.time_source == ML2REC_TIME_MLTIME) {
    meta.poseValid = MlPerception::get().rgbCameraPose(mlTime, &meta.position, &meta.orientation);
  }
  if (meta.captureTNs == 0) {
    c.framesDropped++;
    return ML2REC_ERR_STATE;
  }
  const ssize_t idx = AMediaCodec_dequeueInputBuffer(codec_, 0);
  if (idx < 0) {
    c.framesDropped++;  // the encoder is busy; never wait on the camera thread
    return ML2REC_OK;
  }
  size_t capacity = 0;
  uint8_t* buf = AMediaCodec_getInputBuffer(codec_, idx, &capacity);
  const size_t needed = static_cast<size_t>(inputStride_) * inputSliceHeight_ * 3 / 2;
  if (buf == nullptr || capacity < needed) {
    AMediaCodec_queueInputBuffer(codec_, idx, 0, 0, 0, 0);
    c.framesDropped++;
    return ML2REC_ERR_INTERNAL;
  }
  copyToNv12(f.plane_data, f.plane_row_stride, f.plane_pixel_stride, f.width, f.height, buf,
             inputStride_, inputSliceHeight_, f.pixel_format);
  const int64_t ptsUs = meta.captureTNs / 1000;
  matcher_.add(ptsUs, meta);
  AMediaCodec_queueInputBuffer(codec_, idx, 0, needed, ptsUs, 0);
  if (twin_ && (submitted_ % cfg_.twin_every_n) == 0) {
    twin_->offer(f.plane_data, f.plane_row_stride, f.plane_pixel_stride, f.raw_capture_time_ns);
  }
  ++submitted_;
  return ML2REC_OK;
}

void VideoPipeline::onCaptureResult(int64_t ptsUs, const FrameMeta& meta) {
  if (encoderFailed_) {
    matcher_.lost();
    return;
  }
  matcher_.captured(ptsUs, meta);
}

void VideoPipeline::onCaptureLost() { matcher_.lost(); }

void VideoPipeline::onCameraFailed() { stream_.fail(); }

// ML2's encoder writes parameter sets that players misread: frames padded to 1472 columns without a
// crop, and a limited colour range with no standard.
const uint8_t* VideoPipeline::fixParameterSets(const uint8_t* data, size_t* size) {
  const HevcFix fix = fixHevcSps(data, *size, cfg_.width, cfg_.height, fixedData_);
  if (fix == HevcFix::kUnsupported && !fixWarned_) {
    fixWarned_ = true;
    LOGW("%s: the stream keeps its own size and colour labels", stream_.label().c_str());
  }
  if (fix != HevcFix::kFixed) {
    return data;
  }
  *size = fixedData_.size();
  return fixedData_.data();
}

void VideoPipeline::drain() {
  nameThread("ml2rec-encode");
  const auto metaWait = stream_.source() == ML2REC_SOURCE_CAMERA2 ? kCaptureResultWait
                                                                : std::chrono::milliseconds(0);
  int64_t giveUpNs = 0;  // set once the input has ended: stop waiting for end-of-stream then
  while (true) {
    AMediaCodecBufferInfo info{};
    const ssize_t idx = AMediaCodec_dequeueOutputBuffer(codec_, &info, 10000);
    if (inputEnded_ && giveUpNs == 0) {
      giveUpNs = monotonicNs() + 2000000000LL;
    }
    if (giveUpNs != 0 && monotonicNs() > giveUpNs) {
      LOGW("%s: no end-of-stream from the encoder", stream_.label().c_str());
      break;
    }
    if (idx == AMEDIACODEC_INFO_TRY_AGAIN_LATER || idx == AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED) {
      continue;
    }
    if (idx == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) {
      AMediaFormat* out = AMediaCodec_getOutputFormat(codec_);
      LOGI("%s output format: %s", stream_.label().c_str(), AMediaFormat_toString(out));
      AMediaFormat_delete(out);
      continue;
    }
    if (idx < 0) {
      // Errors return at once and do not go away, for example when the system took the encoder.
      LOGW("%s: the encoder failed: %d", stream_.label().c_str(), static_cast<int>(idx));
      encoderFailed_ = true;
      stream_.fail();
      break;
    }
    size_t size = 0;
    uint8_t* buf = AMediaCodec_getOutputBuffer(codec_, idx, &size);
    const uint8_t* data = buf != nullptr ? buf + info.offset : nullptr;
    size_t dataSize = info.size > 0 ? static_cast<size_t>(info.size) : 0;
    if (data != nullptr && dataSize > 0 &&
        (info.flags & (AMEDIACODEC_BUFFER_FLAG_CODEC_CONFIG | kBufferFlagKeyFrame)) != 0) {
      data = fixParameterSets(data, &dataSize);
    }
    if (info.flags & AMEDIACODEC_BUFFER_FLAG_CODEC_CONFIG) {
      if (data != nullptr && dataSize > 0) stream_.setCodecConfig(data, dataSize);
    } else if (dataSize > 0 && data != nullptr) {
      FrameMeta meta;
      if (matcher_.take(info.presentationTimeUs, &meta, metaWait)) {
        stream_.writeEncoded(data, dataSize, (info.flags & kBufferFlagKeyFrame) != 0,
                             info.presentationTimeUs, meta);
      } else {
        stream_.encodedFrameLost();
        LOGW("%s: no capture metadata for pts %lld", stream_.label().c_str(),
             static_cast<long long>(info.presentationTimeUs));
      }
    }
    const bool eos = (info.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) != 0;
    AMediaCodec_releaseOutputBuffer(codec_, idx, false);
    if (eos) {
      break;
    }
  }
  matcher_.finish();
}

}  // namespace ml2rec
