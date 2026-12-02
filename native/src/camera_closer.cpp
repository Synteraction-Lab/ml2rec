#include "camera_closer.h"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <thread>
#include <vector>

#include "clock.h"
#include "thread_guard.h"
#include "thread_name.h"

namespace ml2rec {

struct ClosingCamera::State {
  std::thread thread;
  StopEvent closed;
  std::atomic<bool> done{false};
};

namespace {

// How often a camera about to open looks again.
constexpr int64_t kPollNs = 10000000;

struct Closing {
  std::mutex mutex;
  std::vector<std::shared_ptr<ClosingCamera::State>> cameras;  // not joined yet
};

// Never freed: a camera may still be closing when the process exits.
Closing& closing() {
  static Closing* c = new Closing;
  return *c;
}

// Under the mutex.
void joinClosed() {
  auto& cameras = closing().cameras;
  for (auto& c : cameras) {
    if (c->done && c->thread.joinable()) c->thread.join();
  }
  cameras.erase(std::remove_if(cameras.begin(), cameras.end(),
                               [](const auto& c) { return !c->thread.joinable(); }),
                cameras.end());
}

}  // namespace

ClosingCamera::ClosingCamera(std::unique_ptr<Camera> camera,
                             std::shared_ptr<GatedCameraListener> listener)
    : state_(std::make_shared<State>()) {
  std::lock_guard<std::mutex> lock(closing().mutex);
  state_->thread = std::thread(
      [state = state_.get(), camera = std::move(camera), listener = std::move(listener)]() mutable {
        nameThread("ml2rec-camclose");
        guardThread("camera close", [&] { camera->stop(); }, [] {});
        camera.reset();
        listener.reset();
        state->done = true;
        state->closed.set();
      });
  closing().cameras.push_back(state_);
}

ClosingCamera::~ClosingCamera() = default;

bool ClosingCamera::waitUntil(int64_t deadlineNs) {
  const int64_t leftNs = deadlineNs - monotonicNs();
  if (!state_->done && leftNs > 0) {
    // On a thread of its own: a thread that waits on the core's clock takes part in a test's
    // ManualClock from then on (tests/manual_clock.h), and the stopping thread goes on to join
    // others that wait on it.
    std::thread([&] { state_->closed.waitForNs(leftNs); }).join();
  }
  if (!state_->done) {
    return false;
  }
  std::lock_guard<std::mutex> lock(closing().mutex);
  joinClosed();
  return true;
}

bool waitForClosingCameras(StopEvent& cancel) {
  while (true) {
    {
      std::lock_guard<std::mutex> lock(closing().mutex);
      joinClosed();
      if (closing().cameras.empty()) return true;
    }
    if (cancel.waitForNs(kPollNs)) return false;
  }
}

}  // namespace ml2rec
