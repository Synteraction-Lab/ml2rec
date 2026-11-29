// The Android half of a video stream: an AMD hardware encoder fed either by raw frames from the
// caller (buffer input, one copy) or by Camera2 through the encoder's input surface (no copy).
#pragma once

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "frame_matcher.h"
#include "ml2rec/ml2rec.h"
#include "video_stream.h"

struct AMediaCodec;
struct ANativeWindow;

namespace ml2rec {

class Camera2Source;

// Saves every Nth source frame as raw NV12, on its own thread, for the frame-accuracy test.
class TwinWriter {
 public:
  TwinWriter(std::string dir, uint32_t width, uint32_t height);
  ~TwinWriter();
  // Copies the frame into a free slot, or drops it. Never blocks.
  void offer(const uint8_t* const planes[3], const uint32_t rowStride[3],
             const uint32_t pixelStride[3], int64_t rawTimeNs);
  uint64_t written() const { return written_; }
  uint64_t dropped() const { return dropped_; }

 private:
  struct Slot {
    std::vector<uint8_t> nv12;
    int64_t rawTimeNs = 0;
    bool full = false;
  };
  void run();

  std::string dir_;
  uint32_t width_, height_;
  std::vector<Slot> slots_;
  std::mutex mutex_;
  std::condition_variable cv_;
  bool running_ = true;
  std::atomic<uint64_t> written_{0}, dropped_{0};
  std::thread thread_;
};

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
  TwinWriter* twin() { return twin_.get(); }
  uint32_t twinEveryN() const { return cfg_.twin_every_n; }

 private:
  void drain();
  void startCamera();
  const uint8_t* fixParameterSets(const uint8_t* data, size_t* size);

  VideoStream& stream_;
  ml2rec_video_config cfg_;
  AMediaCodec* codec_ = nullptr;
  ANativeWindow* inputSurface_ = nullptr;
  std::unique_ptr<Camera2Source> camera_;
  std::unique_ptr<TwinWriter> twin_;
  int32_t inputStride_ = 0;
  int32_t inputSliceHeight_ = 0;
  uint64_t submitted_ = 0;
  bool loggedMicroseconds_ = false;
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
