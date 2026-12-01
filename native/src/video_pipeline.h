// A video stream's encoder, fed either by raw frames from the caller (buffer input, one copy) or by a
// camera through the encoder's input surface (no copy).
#pragma once

#include <atomic>
#include <memory>
#include <thread>
#include <vector>

#include "frame_matcher.h"
#include "ml2rec/ml2rec.h"
#include "video_platform.h"
#include "video_stream.h"

namespace ml2rec {

class VideoPipeline : private CameraListener {
 public:
  explicit VideoPipeline(VideoStream& stream);
  ~VideoPipeline() override;

  int start();
  // Closes the camera, and tells the encoder that no more input comes. May be called twice.
  void stopInput();
  // Then: writes what is in flight and ends the threads. Until it returns the stream must not change.
  void drain();
  int submitFrame(const ml2rec_image_frame& frame);
  // Asks the encoder for a keyframe.
  void requestSync();

 private:
  void onCaptureResult(int64_t ptsUs, const FrameMeta& meta) override;
  void onCaptureLost() override;
  void onCameraFailed() override;
  void drainLoop();
  void startCamera();
  const uint8_t* fixParameterSets(const uint8_t* data, size_t* size);

  VideoStream& stream_;
  ml2rec_video_config cfg_;
  std::unique_ptr<Encoder> encoder_;
  std::unique_ptr<Camera> camera_;
  bool fixWarned_ = false;
  std::vector<uint8_t> fixedData_;  // a keyframe with its parameter sets fixed

  FrameMatcher matcher_;

  enum class State {
    kNew,         // nothing runs
    kRunning,     // frames come in and go out
    kInputEnded,  // the camera is closed; frames still go out
    kDrained,     // the drain thread has ended
  };
  std::atomic<State> state_{State::kNew};
  std::atomic<bool> encoderFailed_{false};
  std::atomic<int64_t> giveUpNs_{0};  // set once the input has ended: stop waiting for end-of-stream
  std::thread drainThread_;
  std::thread cameraStart_;
};

}  // namespace ml2rec
