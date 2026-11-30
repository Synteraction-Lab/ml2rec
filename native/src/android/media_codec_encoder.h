// An AMD hardware H.265 encoder (AMediaCodec), fed by raw frames (one copy) or by its input surface.
#pragma once

#include <string>

#include "video_platform.h"

struct AMediaCodec;
struct ANativeWindow;

namespace ml2rec {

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

}  // namespace ml2rec
