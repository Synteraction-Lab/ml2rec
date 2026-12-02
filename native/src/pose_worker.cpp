#include "pose_worker.h"

#include <cmath>

#include "thread_guard.h"
#include "thread_name.h"
#include "video_platform.h"

namespace ml2rec {
namespace {

// request() signals without the mutex, so a signal can come just before the worker waits. It then
// looks again after this long at the latest.
constexpr int64_t kIdleWaitNs = 20000000;

}  // namespace

FramePoses lookUpPoses(int64_t captureTNs, int64_t mlTimeNs, uint64_t spaceEpoch) {
  FramePoses p;
  p.cameraValid = rgbCameraPose(mlTimeNs, &p.cameraPosition, &p.cameraOrientation);
  p.spaceChanged = XrReader::get().headPoseAt(captureTNs, spaceEpoch, &p.headInWorld) ==
                   XrReader::HeadLookup::kSpaceChanged;
  p.headInMlworld = mlHeadPose(mlTimeNs);
  return p;
}

void PoseWorker::start() {
  closed_ = false;
  stopping_ = false;
  thread_ = std::thread(
      [this] { guardThread("pose thread", [this] { run(); }, [this] { failed_(); }); });
}

void PoseWorker::stop() {
  closed_ = true;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stopping_ = true;
  }
  requested_.notifyOne();
  if (thread_.joinable()) {
    thread_.join();
  }
  std::lock_guard<std::mutex> lock(mutex_);
  results_.clear();
}

bool PoseWorker::request(int64_t ptsUs, int64_t captureTNs, int64_t mlTimeNs, uint64_t spaceEpoch) {
  if (closed_ || !requests_.push({ptsUs, captureTNs, mlTimeNs, spaceEpoch})) {
    queueFull_.fetch_add(1, std::memory_order_relaxed);
    return false;
  }
  requested_.notifyOne();
  return true;
}

bool PoseWorker::take(int64_t ptsUs, FramePoses* out) {
  std::lock_guard<std::mutex> lock(mutex_);
  lastTakenPtsUs_ = ptsUs;
  // Requests are looked up in order: what is older belongs to frames that were not written.
  while (!results_.empty() && results_.front().ptsUs < ptsUs) {
    results_.pop();
  }
  if (results_.empty() || results_.front().ptsUs != ptsUs) {
    ++notReady_;
    return false;
  }
  *out = results_.front().poses;
  results_.pop();
  return true;
}

PoseCounts PoseWorker::counts() const {
  PoseCounts c;
  c.queueFull = queueFull_.load();
  c.notReady = notReady_.load();
  c.worldUnknown = worldUnknown_.load();
  c.mlFailed = mlFailed_.load();
  c.spaceChanged = spaceChanged_.load();
  return c;
}

void PoseWorker::count(const FramePoses& p) {
  if (p.spaceChanged) {
    ++spaceChanged_;
  } else if (std::isnan(p.headInWorld.position.x)) {
    ++worldUnknown_;
  }
  if (!p.cameraValid || std::isnan(p.headInMlworld.position.x)) {
    ++mlFailed_;
  }
}

void PoseWorker::run() {
  nameThread("ml2rec-pose");
  prepareMlPerception();
  Request r;
  while (!stopping_) {
    if (!requests_.pop(&r)) {
      std::unique_lock<std::mutex> lock(mutex_);
      requested_.waitForNs(lock, kIdleWaitNs, [this] { return stopping_ || !requests_.empty(); });
      continue;
    }
    const FramePoses poses = lookUpPoses(r.captureTNs, r.mlTimeNs, r.spaceEpoch);
    count(poses);
    std::lock_guard<std::mutex> lock(mutex_);
    if (r.ptsUs > lastTakenPtsUs_) {  // a frame already written keeps what it had
      results_.push({r.ptsUs, poses});  // drops the oldest, which was never taken
    }
  }
}

}  // namespace ml2rec
