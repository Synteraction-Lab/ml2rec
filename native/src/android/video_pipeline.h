// The Android half of a video stream: an AMD hardware encoder fed either by raw frames from the
// caller (buffer input, one copy) or by Camera2 through the encoder's input surface (no copy).
#pragma once

#include <atomic>
#include <memory>
#include <thread>
#include <vector>

#include "frame_matcher.h"
#include "ml2rec/ml2rec.h"
#include "video_stream.h"

struct AMediaCodec;
struct ANativeWindow;

namespace ml2rec {

class Camera2Source;

class VideoPipeline {
 public:
  explicit VideoPipeline(VideoStream& stream);
  ~VideoPipeline();

  int start();
  void stop();
  int submitFrame(const ml2rec_image_frame& frame);
  // Asks the encoder for a keyframe.
  void requestSync();

  // Called by Camera2Source on its capture-result thread.
  void onCaptureResult(int64_t ptsUs, const FrameMeta& meta);
  void onCaptureLost();
  // Called on the camera's thread when it was taken away or broke.
  void onCameraFailed();

 private:
  void drain();
  void startCamera();
  const uint8_t* fixParameterSets(const uint8_t* data, size_t* size);

  VideoStream& stream_;
  ml2rec_video_config cfg_;
  AMediaCodec* codec_ = nullptr;
  ANativeWindow* inputSurface_ = nullptr;
  std::unique_ptr<Camera2Source> camera_;
  int32_t inputStride_ = 0;
  int32_t inputSliceHeight_ = 0;
  bool fixWarned_ = false;
  std::vector<uint8_t> fixedData_;  // a keyframe with its parameter sets fixed

  FrameMatcher matcher_;

  std::atomic<bool> running_{false};
  std::atomic<bool> inputEnded_{false};
  std::atomic<bool> encoderFailed_{false};
  std::thread drainThread_;
  std::thread cameraStart_;
};

}  // namespace ml2rec
