#include "pose_thread.h"

#include <cmath>

#include "thread_guard.h"
#include "thread_name.h"
#include "video_platform.h"

namespace ml2rec {
namespace {

// The idle thread looks for requests this often, besides being woken.
constexpr int64_t kIdleWaitNs = 20000000;
// How long the drain waits for a lookup under way: lookups took at most 5.1 ms on the desk.
constexpr int64_t kTakeWaitNs = 10000000;

}  // namespace

FramePoses lookUpPoses(int64_t captureTNs, int64_t mlTimeNs, uint64_t spaceEpoch) {
  FramePoses p;
  p.cameraValid = rgbCameraPose(mlTimeNs, &p.cameraPosition, &p.cameraOrientation);
  p.spaceChanged = XrReader::get().headPoseAt(captureTNs, spaceEpoch, &p.headInWorld) ==
                   XrReader::HeadLookup::kSpaceChanged;
  p.headInMlworld = mlHeadPose(mlTimeNs);
  return p;
}

void PoseThread::start() {
  closed_ = false;
  stopping_ = false;
  thread_ = std::thread(
      [this] { guardThread("pose thread", [this] { run(); }, [this] { failed_(); }); });
}

void PoseThread::stop() {
  closed_ = true;
  {
    std::lock_guard<std::mutex> lock(wakeMutex_);
    stopping_ = true;
  }
  requested_.notifyOne();
  {
    std::lock_guard<std::mutex> lock(mutex_);
  }
  looked_.notifyAll();
  if (thread_.joinable()) {
    thread_.join();
  }
  std::lock_guard<std::mutex> lock(mutex_);
  results_.clear();
}

bool PoseThread::request(int64_t ptsUs, int64_t captureTNs, int64_t mlTimeNs, uint64_t spaceEpoch) {
  if (closed_ || !requests_.push({ptsUs, captureTNs, mlTimeNs, spaceEpoch})) {
    queueFull_.fetch_add(1, std::memory_order_relaxed);
    return false;
  }
  {
    // Not contended: the thread holds it only between finding no request and waiting. Without
    // it, the signal could come in between and be lost.
    std::lock_guard<std::mutex> lock(wakeMutex_);
  }
  requested_.notifyOne();
  return true;
}

bool PoseThread::take(int64_t ptsUs, FramePoses* out) {
  std::unique_lock<std::mutex> lock(mutex_);
  const auto arrived = [&] {
    // Requests are looked up in order: what is older belongs to frames that were not written.
    while (!results_.empty() && results_.front().ptsUs < ptsUs) {
      results_.pop();
    }
    return !results_.empty() || stopping_;
  };
  // A lookup under way is waited for briefly. Once a wait was in vain, as when the runtime stalls,
  // no frame waits until a result comes again.
  if (!arrived() && !stalled_ && !looked_.waitForNs(lock, kTakeWaitNs, arrived)) {
    stalled_ = true;
  }
  lastTakenPtsUs_ = ptsUs;
  if (results_.empty() || results_.front().ptsUs != ptsUs) {
    ++notReady_;
    return false;
  }
  *out = results_.front().poses;
  results_.pop();
  return true;
}

PoseCounts PoseThread::counts() const {
  PoseCounts c;
  c.queueFull = queueFull_.load();
  c.notReady = notReady_.load();
  c.worldUnknown = worldUnknown_.load();
  c.mlFailed = mlFailed_.load();
  c.spaceChanged = spaceChanged_.load();
  return c;
}

void PoseThread::count(const FramePoses& p) {
  if (p.spaceChanged) {
    ++spaceChanged_;
  } else if (std::isnan(p.headInWorld.position.x)) {
    ++worldUnknown_;
  }
  if (!p.cameraValid || std::isnan(p.headInMlworld.position.x)) {
    ++mlFailed_;
  }
}

void PoseThread::run() {
  nameThread("ml2rec-pose");
  prepareMlPerception();
  Request r;
  while (!stopping_) {
    if (!requests_.pop(&r)) {
      std::unique_lock<std::mutex> lock(wakeMutex_);
      requested_.waitForNs(lock, kIdleWaitNs, [this] { return stopping_ || !requests_.empty(); });
      continue;
    }
    const FramePoses poses = lookUpPoses(r.captureTNs, r.mlTimeNs, r.spaceEpoch);
    count(poses);
    {
      std::lock_guard<std::mutex> lock(mutex_);
      stalled_ = false;
      if (r.ptsUs > lastTakenPtsUs_) {  // a frame already written keeps what it had
        results_.push({r.ptsUs, poses});  // drops the oldest, which was never taken
      }
    }
    looked_.notifyAll();
  }
}

}  // namespace ml2rec
