// Closes cameras on threads of their own, so that a stop waits for a slow one only so long: after a
// sleep ML2's mixed reality camera took 7.9 s to close. A camera still closing is waited for before
// any camera opens again.
#pragma once

#include <cstdint>
#include <memory>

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

// A camera that holds the encoder's surface until it is freed: when a stop does not wait for it to
// close, the encoder, and its hold, may go first.
class SurfaceHoldingCamera : public Camera {
 public:
  SurfaceHoldingCamera(std::unique_ptr<Camera> camera, void* surface)
      : camera_(std::move(camera)), surface_(surface) {
    holdSurface(surface_);
  }
  ~SurfaceHoldingCamera() override {
    camera_.reset();
    releaseSurface(surface_);
  }
  SurfaceHoldingCamera(const SurfaceHoldingCamera&) = delete;
  SurfaceHoldingCamera& operator=(const SurfaceHoldingCamera&) = delete;

  int start(void*) override { return camera_->start(surface_); }
  void stop() override { camera_->stop(); }

 private:
  std::unique_ptr<Camera> camera_;
  void* surface_;
};

// A camera being closed on its own thread.
class ClosingCamera {
 public:
  // Starts closing it. `listener` is what the camera calls, kept until the camera is closed.
  ClosingCamera(std::unique_ptr<Camera> camera, std::shared_ptr<GatedCameraListener> listener);
  // Does not wait: a camera that is not closed yet goes on closing.
  ~ClosingCamera();

  // Waits until the camera is closed or the time, on monotonicNs(), has come. True if it is closed.
  bool waitUntil(int64_t deadlineNs);

  struct State;

 private:
  std::shared_ptr<State> state_;
};

// Before a camera opens: waits for every camera still closing. False if `cancel` was set first.
bool waitForClosingCameras(StopEvent& cancel);

}  // namespace ml2rec
