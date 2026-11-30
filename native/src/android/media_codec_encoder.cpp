// An AMD hardware H.265 encoder (AMediaCodec), fed by raw frames (one copy) or by its input surface.
#include <android/native_window.h>
#include <media/NdkMediaCodec.h>
#include <media/NdkMediaFormat.h>

#include <cstring>
#include <string>

#include "logging.h"
#include "video_platform.h"

namespace ml2rec {
namespace {

class MediaCodecEncoder : public Encoder {
 public:
  ~MediaCodecEncoder() override;

  int start(const ml2rec_video_config& config, bool surfaceInput) override;
  std::string name() const override { return name_; }
  void* inputSurface() const override { return inputSurface_; }
  void requestSync() override;
  ptrdiff_t fillInput(const ml2rec_image_frame& frame) override;
  void queueInput(ptrdiff_t buffer, int64_t ptsUs) override;
  void endInput() override;
  EncoderOutput dequeue(int64_t timeoutUs) override;
  void release(const EncoderOutput& output) override;

 private:
  size_t inputSize() const { return static_cast<size_t>(inputStride_) * inputSliceHeight_ * 3 / 2; }

  std::string name_;
  AMediaCodec* codec_ = nullptr;
  ANativeWindow* inputSurface_ = nullptr;
  int32_t inputStride_ = 0;
  int32_t inputSliceHeight_ = 0;
};

constexpr int32_t kColorFormatYuv420SemiPlanar = 21;  // NV12
constexpr int32_t kColorFormatSurface = 0x7F000789;
constexpr uint32_t kBufferFlagKeyFrame = 1;
constexpr int32_t kBitrateModeVbr = 1;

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

}  // namespace

std::unique_ptr<Encoder> createEncoder() { return std::make_unique<MediaCodecEncoder>(); }

MediaCodecEncoder::~MediaCodecEncoder() {
  if (codec_ != nullptr) {
    AMediaCodec_stop(codec_);
    AMediaCodec_delete(codec_);
  }
  if (inputSurface_ != nullptr) {
    ANativeWindow_release(inputSurface_);
  }
}

int MediaCodecEncoder::start(const ml2rec_video_config& config, bool surfaceInput) {
  const char* mime = "video/hevc";
  codec_ = AMediaCodec_createEncoderByType(mime);
  if (codec_ == nullptr) {
    LOGW("no encoder for %s", mime);
    return ML2REC_ERR_DEVICE;
  }
  char* name = nullptr;
  if (AMediaCodec_getName(codec_, &name) == AMEDIA_OK && name != nullptr) {
    name_ = name;
    AMediaCodec_releaseName(codec_, name);
  }
  AMediaFormat* format = AMediaFormat_new();
  AMediaFormat_setString(format, AMEDIAFORMAT_KEY_MIME, mime);
  AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_WIDTH, static_cast<int32_t>(config.width));
  AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_HEIGHT, static_cast<int32_t>(config.height));
  AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_COLOR_FORMAT,
                        surfaceInput ? kColorFormatSurface : kColorFormatYuv420SemiPlanar);
  AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_BIT_RATE, static_cast<int32_t>(config.bitrate_bps));
  AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_BITRATE_MODE, kBitrateModeVbr);
  AMediaFormat_setFloat(format, AMEDIAFORMAT_KEY_FRAME_RATE, config.fps);
  const float keyIntervalS =
      config.keyframe_interval_frames > 0 ? config.keyframe_interval_frames / config.fps : 1.0f;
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
    return ML2REC_ERR_DEVICE;
  }
  if (surfaceInput && AMediaCodec_createInputSurface(codec_, &inputSurface_) != AMEDIA_OK) {
    LOGW("encoder input surface failed");
    return ML2REC_ERR_DEVICE;
  }
  if (AMediaCodec_start(codec_) != AMEDIA_OK) {
    LOGW("encoder start failed");
    return ML2REC_ERR_DEVICE;
  }
  if (!surfaceInput) {
    AMediaFormat* in = AMediaCodec_getInputFormat(codec_);
    if (in != nullptr) {
      AMediaFormat_getInt32(in, AMEDIAFORMAT_KEY_STRIDE, &inputStride_);
      AMediaFormat_getInt32(in, AMEDIAFORMAT_KEY_SLICE_HEIGHT, &inputSliceHeight_);
      AMediaFormat_delete(in);
    }
    if (inputStride_ < static_cast<int32_t>(config.width)) inputStride_ = config.width;
    if (inputSliceHeight_ < static_cast<int32_t>(config.height)) inputSliceHeight_ = config.height;
  }
  return ML2REC_OK;
}

void MediaCodecEncoder::requestSync() {
  AMediaFormat* p = AMediaFormat_new();
  AMediaFormat_setInt32(p, "request-sync", 0);
  AMediaCodec_setParameters(codec_, p);
  AMediaFormat_delete(p);
}

ptrdiff_t MediaCodecEncoder::fillInput(const ml2rec_image_frame& f) {
  const ssize_t idx = AMediaCodec_dequeueInputBuffer(codec_, 0);
  if (idx < 0) {
    return ML2REC_ERR_STATE;
  }
  size_t capacity = 0;
  uint8_t* buf = AMediaCodec_getInputBuffer(codec_, idx, &capacity);
  if (buf == nullptr || capacity < inputSize()) {
    AMediaCodec_queueInputBuffer(codec_, idx, 0, 0, 0, 0);
    return ML2REC_ERR_INTERNAL;
  }
  copyToNv12(f.plane_data, f.plane_row_stride, f.plane_pixel_stride, f.width, f.height, buf,
             inputStride_, inputSliceHeight_, f.pixel_format);
  return idx;
}

void MediaCodecEncoder::queueInput(ptrdiff_t buffer, int64_t ptsUs) {
  AMediaCodec_queueInputBuffer(codec_, buffer, 0, inputSize(), ptsUs, 0);
}

void MediaCodecEncoder::endInput() {
  if (inputSurface_ != nullptr) {
    AMediaCodec_signalEndOfInputStream(codec_);
    return;
  }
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

EncoderOutput MediaCodecEncoder::dequeue(int64_t timeoutUs) {
  EncoderOutput out;
  AMediaCodecBufferInfo info{};
  const ssize_t idx = AMediaCodec_dequeueOutputBuffer(codec_, &info, timeoutUs);
  if (idx == AMEDIACODEC_INFO_TRY_AGAIN_LATER || idx == AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED) {
    return out;
  }
  if (idx == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) {
    AMediaFormat* format = AMediaCodec_getOutputFormat(codec_);
    LOGI("%s output format: %s", name_.c_str(), AMediaFormat_toString(format));
    AMediaFormat_delete(format);
    return out;
  }
  if (idx < 0) {
    // Errors return at once and do not go away, for example when the system took the encoder.
    LOGW("%s failed: %d", name_.c_str(), static_cast<int>(idx));
    out.kind = EncoderOutput::Kind::kFailed;
    return out;
  }
  size_t capacity = 0;
  const uint8_t* buf = AMediaCodec_getOutputBuffer(codec_, idx, &capacity);
  out.kind = info.flags & AMEDIACODEC_BUFFER_FLAG_CODEC_CONFIG ? EncoderOutput::Kind::kCodecConfig
                                                               : EncoderOutput::Kind::kFrame;
  out.data = buf != nullptr ? buf + info.offset : nullptr;
  out.size = buf != nullptr && info.size > 0 ? static_cast<size_t>(info.size) : 0;
  out.ptsUs = info.presentationTimeUs;
  out.keyframe = (info.flags & kBufferFlagKeyFrame) != 0;
  out.end = (info.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) != 0;
  out.buffer = idx;
  return out;
}

void MediaCodecEncoder::release(const EncoderOutput& output) {
  AMediaCodec_releaseOutputBuffer(codec_, static_cast<size_t>(output.buffer), false);
}

}  // namespace ml2rec
