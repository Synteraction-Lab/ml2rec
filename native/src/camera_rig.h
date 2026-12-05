// Opens and closes cameras on threads of their own, so that a stop waits for a slow one only so long:
// after a sleep ML2's mixed reality camera took 7.9 s to close, and an open has no bound. A camera
// still closing is waited for before any camera opens again.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

#include "call_gate.h"
#include "stop_event.h"
#include "video_platform.h"

namespace ml2rec {

// Passes a camera's calls on until it is closed, after which they are dropped: a camera left to
// close on its own may call it for a while still.
class GatedCameraListener : public CameraListener {
 public:
  explicit GatedCameraListener(CameraListener& target) : target_(target) { gate_.open(); }
  // Returns once no call is under way. Any thread.
  void close() { gate_.close(); }
  // Runs `f` if the gate is open, as a call of the camera's.
  template <typename F>
  void call(F&& f) {
    const CallGate::Pass pass(gate_);
    if (pass) f();
  }

  void onCaptureResult(int64_t ptsUs, const FrameMeta& meta) override {
    const CallGate::Pass pass(gate_);
    if (pass) target_.onCaptureResult(ptsUs, meta);
  }
  void onCaptureLost() override {
    const CallGate::Pass pass(gate_);
    if (pass) target_.onCaptureLost();
  }
  void onCameraFailed() override {
    const CallGate::Pass pass(gate_);
    if (pass) target_.onCameraFailed();
  }

 private:
  CameraListener& target_;
  CallGate gate_;
};

// The same for a frame reader.
class GatedReaderListener : public FrameReaderListener {
 public:
  explicit GatedReaderListener(FrameReaderListener& target) : target_(target) { gate_.open(); }
  void close() { gate_.close(); }

  void onImage(const ml2rec_image_frame& image) override {
    const CallGate::Pass pass(gate_);
    if (pass) target_.onImage(image);
  }
  void onReaderFailed() override {
    const CallGate::Pass pass(gate_);
    if (pass) target_.onReaderFailed();
  }

 private:
  FrameReaderListener& target_;
  CallGate gate_;
};

// A camera, and the live-frame reader beside it, as one start opens them, on a thread of its own once
// no camera is closing. Each reaches what it records for only through its gate, so the rig may outlive
// it: at a stop the closer takes the rig whole, the opening included. It holds the encoder's surface
// until it is freed, as the encoder may go first.
class CameraRig {
 public:
  // `reader` is null without live frames.
  CameraRig(CameraListener& camera, FrameReaderListener* reader, const VideoConfig& config,
            void* surface);
  // After close(), or with no open().
  ~CameraRig();
  CameraRig(const CameraRig&) = delete;
  CameraRig& operator=(const CameraRig&) = delete;

  // Starts opening. `failed` runs, through the camera's gate, if the camera does not open;
  // `opened` (optional) runs, through the same gate, once the camera has started streaming.
  void open(std::function<void()> failed, std::function<void()> opened = {});
  // Reopens only the live-frame reader on its own thread without disturbing the recording camera.
  bool reopenReader();
  // True while it opens.
  bool opening() const { return opening_; }
  // No image is heard after it returns.
  void closeReaderGate() { readerListener_ ? readerListener_->close() : void(); }
  // Nothing is heard after it returns.
  void closeGates();
  // Gives up a wait to open, waits for the opening to end, then closes the reader and the camera.
  // Blocks for as long as they take: on the closer's thread.
  void close();

 private:
  void openCamera(const std::function<void()>& failed, const std::function<void()>& opened);

  const VideoConfig cfg_;
  void* const surface_;
  GatedCameraListener listener_;
  std::unique_ptr<GatedReaderListener> readerListener_;
  std::unique_ptr<Camera> camera_;
  std::unique_ptr<Camera> reader_;
  StopEvent cancel_;
  std::atomic<bool> cancelled_{false};  // cancel_, read without waiting
  std::atomic<bool> opening_{false};
  std::atomic<bool> readerReopening_{false};
  std::mutex readerMutex_;  // guards readerThread_ lifecycle against close()
  std::thread thread_;
  std::thread readerThread_;
};

// What is being closed on its own thread.
class ClosingCamera {
 public:
  // Starts running `close` on its own thread. With `serialize`, waits for any other serialized
  // close (stop / eviction / resume) so ML2's CV and MR cameras do not close concurrently.
  explicit ClosingCamera(std::function<void()> close, bool serialize = false);
  // Does not wait: what is not closed yet goes on closing.
  ~ClosingCamera();

  // Waits until it is closed or the time, on monotonicNs(), has come. True if it is closed.
  bool waitUntil(int64_t deadlineNs);

  struct State;

 private:
  std::shared_ptr<State> state_;
};

// Before a camera opens: waits for every camera still closing. False if `cancel` was set first.
bool waitForClosingCameras(StopEvent& cancel);

// Joins any background camera-close threads that have already finished, without waiting.
void joinClosedCameras();

}  // namespace ml2rec
