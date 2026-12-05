#include "camera_rig.h"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <thread>
#include <vector>

#include "clock.h"
#include "logging.h"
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
  // ML2's MR camera stalls when closed concurrently with CV; serialize all background closes.
  std::mutex closeOrderMutex;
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

CameraRig::CameraRig(CameraListener& camera, FrameReaderListener* reader, const VideoConfig& config,
                     void* surface)
    : cfg_(config), surface_(surface), listener_(camera) {
  if (reader != nullptr) readerListener_ = std::make_unique<GatedReaderListener>(*reader);
  if (surface_ != nullptr) holdSurface(surface_);
}

CameraRig::~CameraRig() {
  if (thread_.joinable()) thread_.join();
  if (readerThread_.joinable()) readerThread_.join();
  reader_.reset();
  camera_.reset();
  if (surface_ != nullptr) releaseSurface(surface_);
}

void CameraRig::open(std::function<void()> failed, std::function<void()> opened) {
  opening_ = true;
  try {
    thread_ = std::thread([this, failed = std::move(failed), opened = std::move(opened)] {
      nameThread("ml2rec-camera");
      guardThread("camera", [&] { openCamera(failed, opened); }, [&] { listener_.call(failed); });
      opening_ = false;
    });
  } catch (...) {
    opening_ = false;
    throw;
  }
}

void CameraRig::openCamera(const std::function<void()>& failed,
                           const std::function<void()>& opened) {
  if (!waitForClosingCameras(cancel_)) return;
  camera_ = createCamera(listener_, cfg_);
  if (camera_ == nullptr || camera_->start(surface_) != ML2REC_OK) {
    listener_.call(failed);
    if (camera_ != nullptr) camera_->stop();  // what it opened is free for others now, not at the stop
    camera_.reset();
    return;
  }
  if (opened) listener_.call(opened);
  if (readerListener_ == nullptr || cancelled_) return;
  // Without it the recording goes on, and the app gets no frames.
  reader_ = createFrameReader(*readerListener_, cfg_);
  if (reader_ == nullptr || reader_->start(nullptr) != ML2REC_OK) {
    LOGW("live frames: the main camera's reader did not start");
    if (reader_ != nullptr) reader_->stop();
    reader_.reset();
    readerListener_->onReaderFailed();
  }
}

bool CameraRig::reopenReader() {
  std::thread previous;
  {
    std::lock_guard<std::mutex> lock(readerMutex_);
    if (opening_ || cancelled_ || readerListener_ == nullptr || readerReopening_.exchange(true)) {
      return false;
    }
    previous = std::move(readerThread_);
    readerThread_ = std::thread([this] {
      nameThread("ml2rec-camera");
      guardThread(
          "frame reader",
          [this] {
            if (reader_ != nullptr) {
              reader_->stop();
              reader_.reset();
            }
            if (cancelled_ || !waitForClosingCameras(cancel_)) return;
            reader_ = createFrameReader(*readerListener_, cfg_);
            if (reader_ == nullptr || reader_->start(nullptr) != ML2REC_OK) {
              LOGW("live frames: the main camera's reader did not reopen");
              if (reader_ != nullptr) reader_->stop();
              reader_.reset();
              readerListener_->onReaderFailed();
            }
          },
          [this] { readerListener_->onReaderFailed(); });
      readerReopening_ = false;
    });
  }
  if (previous.joinable()) previous.join();
  return true;
}

void CameraRig::closeGates() {
  listener_.close();
  closeReaderGate();
}

void CameraRig::close() {
  std::thread readerThread;
  {
    std::lock_guard<std::mutex> lock(readerMutex_);
    cancelled_ = true;
    readerThread = std::move(readerThread_);
  }
  cancel_.set();
  if (thread_.joinable()) thread_.join();
  if (readerThread.joinable()) readerThread.join();
  if (reader_ != nullptr) {
    reader_->stop();
    reader_.reset();
  }
  if (camera_ != nullptr) {
    camera_->stop();
    camera_.reset();
  }
}

ClosingCamera::ClosingCamera(std::function<void()> close, bool serialize)
    : state_(std::make_shared<State>()) {
  std::lock_guard<std::mutex> lock(closing().mutex);
  joinClosed();
  state_->thread =
      std::thread([state = state_.get(), close = std::move(close), serialize]() mutable {
        nameThread("ml2rec-camclose");
        guardThread("camera close",
                    [&] {
                      std::unique_lock<std::mutex> serial(closing().closeOrderMutex,
                                                          std::defer_lock);
                      if (serialize) serial.lock();
                      close();
                    },
                    [] {});
        close = nullptr;  // what it closed is freed here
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

void joinClosedCameras() {
  std::lock_guard<std::mutex> lock(closing().mutex);
  joinClosed();
}

}  // namespace ml2rec
