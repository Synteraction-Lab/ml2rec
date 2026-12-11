#include "camera_rig.h"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "clock.h"
#include "logging.h"
#include "monotonic_condition.h"
#include "thread_guard.h"
#include "thread_name.h"

namespace ml2rec {

struct ClosingCamera::State {
  std::thread thread;
  StopEvent closed;
  std::atomic<bool> done{false};
  std::string label;
  std::shared_ptr<CameraCloseTrace> trace;
};

namespace {

// How often a camera about to open looks again.
constexpr int64_t kPollNs = 10000000;

// Bounded CLOCK_MONOTONIC serialization lock for Camera2 hardware closes (never uses API 29's
// CLOCK_REALTIME timed_mutex/condition_variable, and respects ManualClock in host tests).
struct SerialCloseLock {
  std::mutex mutex;
  MonotonicCondition free;
  bool held = false;
  int64_t holderStartNs = 0;
  std::string holderLabel;

  bool tryLock(const std::string& label, int64_t timeoutNs, std::string* heldBy,
               int64_t* heldForNs) {
    const int64_t startNs = monotonicNs();
    std::unique_lock<std::mutex> lock(mutex);
    while (held) {
      const int64_t now = monotonicNs();
      const int64_t elapsed = now - startNs;
      if (timeoutNs >= 0 && elapsed >= timeoutNs) {
        if (heldBy != nullptr) *heldBy = holderLabel;
        if (heldForNs != nullptr) *heldForNs = now - holderStartNs;
        return false;
      }
      const int64_t stepNs =
          timeoutNs >= 0 ? std::min<int64_t>(kPollNs, timeoutNs - elapsed) : kPollNs;
      free.waitForNs(lock, stepNs, [this] { return !held; });
    }
    held = true;
    holderStartNs = monotonicNs();
    holderLabel = label.empty() ? "camera" : label;
    return true;
  }

  void unlock() {
    {
      std::lock_guard<std::mutex> lock(mutex);
      held = false;
      holderLabel.clear();
    }
    free.notifyOne();
  }
};

struct Closing {
  std::mutex mutex;
  std::vector<std::shared_ptr<ClosingCamera::State>> cameras;  // not joined yet
  // ML2's MR camera stalls when closed concurrently with CV; serialize hardware closes with a bound.
  SerialCloseLock serialLock;
  std::atomic<int64_t> serialBoundNs{kDefaultSerialCloseBoundNs};
  std::atomic<int64_t> waitBoundNs{kDefaultWaitClosingBoundNs};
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

// Under closing().mutex.
std::string describeClosingLocked() {
  std::string out;
  for (const auto& c : closing().cameras) {
    if (c->done) continue;
    if (!out.empty()) out += "; ";
    out += c->label.empty() ? "camera" : c->label;
    if (c->trace) {
      out += "(" + c->trace->format() + ")";
    }
  }
  return out;
}

}  // namespace

CameraRig::CameraRig(CameraListener& camera, FrameReaderListener* reader, const VideoConfig& config,
                     void* surface)
    : cfg_(config),
      surface_(surface),
      closeTrace_(std::make_shared<CameraCloseTrace>()),
      listener_(camera) {
  if (reader != nullptr) readerListener_ = std::make_unique<GatedReaderListener>(*reader);
  if (surface_ != nullptr) holdSurface(surface_);
}

CameraRig::~CameraRig() {
  if (thread_.joinable()) thread_.join();
  if (readerThread_.joinable()) readerThread_.join();
  if (reader_ != nullptr) {
    reader_->releaseReader();
    reader_.reset();
  }
  if (camera_ != nullptr) {
    camera_->releaseReader();
    camera_.reset();
  }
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
  if (!waitForClosingCameras(cancel_)) {
    if (!cancelled_) {
      LOGW("camera open aborted: timed out waiting for previous camera(s) to close");
      listener_.call(failed);
    }
    return;
  }
  if (cfg_.source == VideoSource::kCamera2Fanout) {
    if (readerListener_ != nullptr) {
      camera_ = createFanoutCamera(listener_, *readerListener_, cfg_);
    }
  } else {
    camera_ = createCamera(listener_, cfg_);
  }
  if (camera_ != nullptr) camera_->setCloseTrace(closeTrace_.get());
  if (camera_ == nullptr || camera_->start(surface_) != ML2REC_OK) {
    listener_.call(failed);
    if (camera_ != nullptr) {
      camera_->stop();  // what it opened is free for others now, not at the stop
      camera_->releaseReader();
    }
    camera_.reset();
    return;
  }
  if (opened) listener_.call(opened);
  if (cfg_.source == VideoSource::kCamera2Fanout || readerListener_ == nullptr || cancelled_) return;
  // Without it the recording goes on, and the app gets no frames.
  reader_ = createFrameReader(*readerListener_, cfg_);
  if (reader_ != nullptr) reader_->setCloseTrace(closeTrace_.get());
  if (reader_ == nullptr || reader_->start(nullptr) != ML2REC_OK) {
    LOGW("live frames: the main camera's reader did not start");
    if (reader_ != nullptr) {
      reader_->stop();
      reader_->releaseReader();
    }
    reader_.reset();
    readerListener_->onReaderFailed();
  }
}

bool CameraRig::reopenReader() {
  if (cfg_.source == VideoSource::kCamera2Fanout) {
    return false;
  }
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
              reader_->releaseReader();
              reader_.reset();
            }
            if (cancelled_) return;
            if (!waitForClosingCameras(cancel_)) {
              if (!cancelled_) {
                LOGW("live frames: timed out waiting for closing cameras before reader reopen");
                readerListener_->onReaderFailed();
              }
              return;
            }
            reader_ = createFrameReader(*readerListener_, cfg_);
            if (reader_ != nullptr) reader_->setCloseTrace(closeTrace_.get());
            if (reader_ == nullptr || reader_->start(nullptr) != ML2REC_OK) {
              LOGW("live frames: the main camera's reader did not reopen");
              if (reader_ != nullptr) {
                reader_->stop();
                reader_->releaseReader();
              }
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

void CameraRig::closeHardware() {
  closeTrace_->setRigStage("cancelOpen");
  std::thread readerThread;
  {
    std::lock_guard<std::mutex> lock(readerMutex_);
    cancelled_ = true;
    readerThread = std::move(readerThread_);
  }
  cancel_.set();
  closeTrace_->setRigStage("joinOpenThread");
  if (thread_.joinable()) thread_.join();
  closeTrace_->setRigStage("joinReaderThread");
  if (readerThread.joinable()) readerThread.join();
  closeTrace_->setRigStage("stopReaderHw");
  if (reader_ != nullptr) {
    reader_->stop();
  }
  closeTrace_->setRigStage("stopCameraHw");
  if (camera_ != nullptr) {
    camera_->stop();
  }
  closeTrace_->setRigStage("hwStopped");
}

void CameraRig::releaseReaders() {
  closeTrace_->setRigStage("releaseReaders");
  if (reader_ != nullptr) {
    reader_->releaseReader();
    reader_.reset();
  }
  if (camera_ != nullptr) {
    camera_->releaseReader();
    camera_.reset();
  }
  closeTrace_->setRigStage("done");
}

void CameraRig::close() {
  closeHardware();
  releaseReaders();
}

ClosingCamera::ClosingCamera(std::function<void()> closeHardware, bool serialize,
                             std::function<void()> afterUnlock, std::string label,
                             std::shared_ptr<CameraCloseTrace> trace)
    : state_(std::make_shared<State>()) {
  state_->label = std::move(label);
  state_->trace = std::move(trace);
  std::lock_guard<std::mutex> lock(closing().mutex);
  joinClosed();
  state_->thread = std::thread([state = state_.get(), closeHardware = std::move(closeHardware),
                                afterUnlock = std::move(afterUnlock), serialize]() mutable {
    nameThread("ml2rec-camclose");
    guardThread(
        "camera close",
        [&] {
          struct UnlockGuard {
            bool active = false;
            ~UnlockGuard() {
              if (active) closing().serialLock.unlock();
            }
          } serial;
          if (serialize) {
            if (state->trace) state->trace->setRigStage("waitSerialLock");
            std::string heldBy;
            int64_t heldForNs = 0;
            const int64_t boundNs = closing().serialBoundNs.load(std::memory_order_relaxed);
            serial.active = closing().serialLock.tryLock(state->label, boundNs, &heldBy, &heldForNs);
            if (!serial.active) {
              LOGW("camera close(%s): serial lock timed out after %.1f s (held by %s for %.1f s); "
                   "proceeding",
                   state->label.empty() ? "camera" : state->label.c_str(), nsToSeconds(boundNs),
                   heldBy.c_str(), nsToSeconds(heldForNs));
            }
          }
          if (closeHardware) closeHardware();
        },
        [] {});
    // Reader teardown runs strictly outside serialLock so an AImageReader cannot stall MR close.
    guardThread("camera reader release",
                [&] {
                  if (afterUnlock) afterUnlock();
                },
                [] {});
    closeHardware = nullptr;  // what it closed is freed here
    afterUnlock = nullptr;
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

bool waitForClosingCameras(StopEvent& cancel, int64_t timeoutNs) {
  const int64_t boundNs =
      timeoutNs == -2 ? closing().waitBoundNs.load(std::memory_order_relaxed) : timeoutNs;
  const int64_t startNs = monotonicNs();
  while (true) {
    std::string stuck;
    size_t count = 0;
    {
      std::lock_guard<std::mutex> lock(closing().mutex);
      joinClosed();
      if (closing().cameras.empty()) return true;
      count = closing().cameras.size();
      if (boundNs >= 0 && monotonicNs() - startNs >= boundNs) {
        stuck = describeClosingLocked();
      }
    }
    if (boundNs >= 0 && monotonicNs() - startNs >= boundNs) {
      LOGW("waitForClosingCameras timed out after %.1f s with %zu camera(s) still closing: %s",
           nsToSeconds(monotonicNs() - startNs), count, stuck.c_str());
      return false;
    }
    if (cancel.waitForNs(kPollNs)) return false;
  }
}

void joinClosedCameras() {
  std::lock_guard<std::mutex> lock(closing().mutex);
  joinClosed();
}

void setCameraCloseBoundsForTest(int64_t serialBoundNs, int64_t waitBoundNs) {
  closing().serialBoundNs.store(
      serialBoundNs < 0 ? kDefaultSerialCloseBoundNs : serialBoundNs, std::memory_order_relaxed);
  closing().waitBoundNs.store(waitBoundNs < 0 ? kDefaultWaitClosingBoundNs : waitBoundNs,
                              std::memory_order_relaxed);
}

}  // namespace ml2rec
