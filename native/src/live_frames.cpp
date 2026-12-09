#include "live_frames.h"

#include <algorithm>

#include <cmath>
#include <cstdint>
#include <cstring>

#include "clock.h"
#include "logging.h"
#include "nv12.h"
#include "pose_thread.h"
#include "thread_guard.h"
#include "thread_name.h"

namespace ml2rec {
namespace {

// The idle thread looks for work this often, besides being woken.
constexpr int64_t kIdleWaitNs = 20000000;

void put(const Pose& pose, float* txyz, float* qxyzw) {
  txyz[0] = pose.position.x;
  txyz[1] = pose.position.y;
  txyz[2] = pose.position.z;
  qxyzw[0] = pose.orientation.x;
  qxyzw[1] = pose.orientation.y;
  qxyzw[2] = pose.orientation.z;
  qxyzw[3] = pose.orientation.w;
}

}  // namespace

ml2rec_live_frame liveFrameMeta(const FrameMeta& meta) {
  ml2rec_live_frame f{};
  f.t_ns = meta.captureTNs;
  f.raw_capture_time_ns = meta.rawTimeNs;
  f.capture_ml_time_ns = meta.captureMlTimeNs;
  f.frame_number = meta.frameNumber;
  f.capture_time_source = static_cast<uint32_t>(meta.captureTimeSource);
  f.intrinsics_valid = meta.intrinsicsValid ? 1 : 0;
  std::memcpy(f.intrinsics, meta.intrinsics, sizeof(f.intrinsics));
  f.exposure_s = meta.exposureS;
  f.gain = meta.gain;
  f.pose_valid = meta.poseValid ? 1 : 0;
  const Pose camera = meta.poseValid ? Pose{meta.position, meta.orientation} : Pose::unknown();
  put(camera, f.t_mlworld_camera_txyz_m, f.t_mlworld_camera_qxyzw);
  put(meta.headInWorld, f.t_world_head_txyz_m, f.t_world_head_qxyzw);
  put(meta.headInMlworld, f.t_mlworld_head_txyz_m, f.t_mlworld_head_qxyzw);
  // NaN in any of them makes it NaN.
  put(compose(compose(meta.headInWorld, inverse(meta.headInMlworld)), camera),
      f.t_world_camera_txyz_m, f.t_world_camera_qxyzw);
  return f;
}

LiveFrameRing::LiveFrameRing(uint32_t width, uint32_t height, uint32_t intervalFrames)
    : width_(width), height_(height), intervalFrames_(intervalFrames), slots_(kSlots) {
  for (Slot& s : slots_) {
    s.pixels.resize(static_cast<size_t>(width) * height * 3 / 2);
  }
}

int LiveFrameRing::pickSlot() {
  int free = -1, awaiting = -1;
  for (size_t i = 0; i < slots_.size(); ++i) {
    const Slot& s = slots_[i];
    if (s.holds > 0 || static_cast<int>(i) == latest_) {
      continue;
    }
    if (s.state == State::kFree || s.state == State::kReady) {
      if (free < 0 || s.sequence < slots_[free].sequence) free = static_cast<int>(i);
    } else if (s.state == State::kAwaiting) {
      if (awaiting < 0 || s.frame.raw_capture_time_ns < slots_[awaiting].frame.raw_capture_time_ns) {
        awaiting = static_cast<int>(i);
      }
    }
  }
  if (free < 0 && awaiting >= 0) {
    ++stats_.frames_unmatched;  // its result is late or lost: the newer frame has it
    return awaiting;
  }
  return free;
}

bool LiveFrameRing::offerImage(const ml2rec_image_frame& image, int64_t arrivalTNs) {
  if (image.width != width_ || image.height != height_ || !validNv12Input(image)) {
    uint64_t invalid = 0;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      ++stats_.frames_in;
      invalid = ++stats_.frames_invalid;
    }
    if (invalid == 1 || (invalid & (invalid - 1)) == 0) {
      LOGW("live frames: rejected invalid image #%llu (%ux%u, fmt=%u)",
           static_cast<unsigned long long>(invalid), image.width, image.height, image.pixel_format);
    }
    return false;
  }
  const bool wanted = offered_++ % intervalFrames_ == 0;
  int slot;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    ++stats_.frames_in;
    if (!wanted) {
      return false;
    }
    slot = pickSlot();
    if (slot < 0) {
      ++stats_.frames_skipped;
      return false;
    }
    slots_[slot].state = State::kWriting;
  }
  Slot& s = slots_[slot];
  copyToNv12(image, s.pixels.data(), width_, height_);
  std::lock_guard<std::mutex> lock(mutex_);
  const int64_t rawNs = image.raw_capture_time_ns;
  s.frame = {};
  s.frame.raw_capture_time_ns = rawNs;
  s.frame.arrival_t_ns = arrivalTNs;
  while (!results_.empty() && results_.front().meta.rawTimeNs < rawNs) {
    results_.pop();  // frames that were not copied
  }
  if (rawNs <= latestRawNs_) {
    s.state = State::kFree;  // a newer frame is out already
    ++stats_.frames_unmatched;
  } else if (!results_.empty() && results_.front().meta.rawTimeNs == rawNs) {
    pair(slot, results_.front());
    results_.pop();
    return true;
  } else {
    s.state = State::kAwaiting;
  }
  return false;
}

void LiveFrameRing::addResult(const Result& result) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (result.meta.rawTimeNs <= latestRawNs_) {
    return;
  }
  for (size_t i = 0; i < slots_.size(); ++i) {
    if (slots_[i].state == State::kAwaiting &&
        slots_[i].frame.raw_capture_time_ns == result.meta.rawTimeNs) {
      pair(i, result);
      return;
    }
  }
  results_.push(result);  // drops the oldest
}

void LiveFrameRing::pair(size_t slot, const Result& result) {
  slots_[slot].result = result;
  slots_[slot].state = State::kPaired;
}

bool LiveFrameRing::takePair(size_t* slot, Result* result) {
  std::lock_guard<std::mutex> lock(mutex_);
  int oldest = -1;
  for (size_t i = 0; i < slots_.size(); ++i) {
    if (slots_[i].state == State::kPaired &&
        (oldest < 0 || slots_[i].frame.raw_capture_time_ns < slots_[oldest].frame.raw_capture_time_ns)) {
      oldest = static_cast<int>(i);
    }
  }
  if (oldest < 0) {
    return false;
  }
  slots_[oldest].state = State::kPosing;
  *slot = static_cast<size_t>(oldest);
  *result = slots_[oldest].result;
  return true;
}

void LiveFrameRing::publishPair(size_t slot, const ml2rec_live_frame& meta) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (slots_[slot].state != State::kPosing) {
    return;
  }
  if (meta.raw_capture_time_ns <= latestRawNs_) {
    slots_[slot].state = State::kFree;  // a newer frame is out already
    return;
  }
  publish(slot, meta);
}

void LiveFrameRing::publish(size_t slot, const ml2rec_live_frame& meta) {
  Slot& s = slots_[slot];
  const int64_t arrivalTNs = s.frame.arrival_t_ns;
  s.frame = meta;
  s.frame.arrival_t_ns = arrivalTNs;
  s.frame.data = s.pixels.data();
  s.frame.width = width_;
  s.frame.height = height_;
  s.sequence = ++sequence_;
  s.frame.lease = s.sequence * kSlots + slot;
  s.state = State::kReady;
  latest_ = static_cast<int>(slot);
  latestRawNs_ = meta.raw_capture_time_ns;
  ++stats_.frames_published;
  for (Slot& other : slots_) {
    if (other.state == State::kAwaiting && other.frame.raw_capture_time_ns < latestRawNs_) {
      other.state = State::kFree;  // its result was lost: it can never be the newest
      ++stats_.frames_unmatched;
    }
  }
  while (!results_.empty() && results_.front().meta.rawTimeNs <= latestRawNs_) {
    results_.pop();
  }
}

int LiveFrameRing::acquire(ml2rec_live_frame* out) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (latest_ < 0) {
    return ML2REC_ERR_STATE;
  }
  Slot& s = slots_[latest_];
  if (s.holds == kLeasesPerSlot) {
    return ML2REC_ERR_STATE;
  }
  // Each its own, so that releasing one twice cannot release another holder's.
  const uint64_t lease = nextLease_++ * kSlots + static_cast<uint64_t>(latest_);
  s.leases[s.holds++] = lease;
  *out = s.frame;
  out->lease = lease;
  return ML2REC_OK;
}

int LiveFrameRing::release(uint64_t lease) {
  std::lock_guard<std::mutex> lock(mutex_);
  const uint64_t slot = lease % kSlots;
  Slot& s = slots_[slot];
  const auto end = s.leases.begin() + s.holds;
  const auto held = std::find(s.leases.begin(), end, lease);
  if (held == end || s.state != State::kReady) {
    return ML2REC_ERR_INVALID_ARG;
  }
  *held = *(end - 1);
  --s.holds;
  return ML2REC_OK;
}

ml2rec_live_frame_stats LiveFrameRing::stats() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return stats_;
}

LiveFrames::LiveFrames(const VideoConfig& config)
    : ring_(config.width, config.height, config.liveFrameIntervalFrames) {}

LiveFrames::~LiveFrames() { stop(); }

void LiveFrames::start() {
  stopping_ = false;
  thread_ = std::thread([this] {
    guardThread("live frames", [this] { run(); }, [] {});
  });
}

void LiveFrames::stop() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stopping_ = true;
  }
  requested_.notifyOne();
  if (thread_.joinable()) {
    thread_.join();
    const ml2rec_live_frame_stats s = ring_.stats();
    LOGI("live frames: %llu in, %llu published, %llu skipped while the app held them, %llu without "
         "a capture result, %llu invalid (%llu results lost)",
         static_cast<unsigned long long>(s.frames_in),
         static_cast<unsigned long long>(s.frames_published),
         static_cast<unsigned long long>(s.frames_skipped),
         static_cast<unsigned long long>(s.frames_unmatched),
         static_cast<unsigned long long>(s.frames_invalid),
         static_cast<unsigned long long>(requestsLost_.load()));
  }
}

void LiveFrames::captured(const FrameMeta& meta, uint64_t spaceEpoch) {
  if (stopping_ || !requests_.push({meta, spaceEpoch})) {
    requestsLost_.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  wake();
}

void LiveFrames::onImage(const ml2rec_image_frame& image) {
  readerFailed_ = false;  // a reader reopened after a pause
  bool paired = false;
  guardThread("live image", [&] { paired = ring_.offerImage(image, monotonicNs()); }, [] {});
  if (paired) {
    paired_ = true;
    wake();
  }
}

void LiveFrames::wake() {
  {
    // Not contended: the thread holds it only between finding no work and waiting. Without it, the
    // signal could come in between and be lost.
    std::lock_guard<std::mutex> lock(mutex_);
  }
  requested_.notifyOne();
}

void LiveFrames::onReaderFailed() {
  if (!readerFailed_.exchange(true)) LOGW("live frames: the main camera's reader failed");
}

void LiveFrames::run() {
  nameThread("ml2rec-live");
  LiveFrameRing::Result r;
  size_t slot = 0;
  while (!stopping_) {
    paired_ = false;
    bool worked = false;
    while (requests_.pop(&r)) {
      ring_.addResult(r);
      worked = true;
    }
    // Only the frames the ring keeps, paired with their pixels, are looked up.
    while (!stopping_ && ring_.takePair(&slot, &r)) {
      FrameMeta& m = r.meta;
      if (m.captureMlTimeNs != 0) {
        // The runtime calls can stall: the app then gets its frames later, the recording is not
        // touched.
        const FramePoses p = lookUpPoses(m.captureTNs, m.captureMlTimeNs, r.spaceEpoch);
        m.poseValid = p.cameraValid;
        m.position = p.cameraPosition;
        m.orientation = p.cameraOrientation;
        m.headInWorld = p.headInWorld;
        m.headInMlworld = p.headInMlworld;
      }
      ring_.publishPair(slot, liveFrameMeta(m));
      worked = true;
    }
    if (!worked) {
      std::unique_lock<std::mutex> lock(mutex_);
      requested_.waitForNs(lock, kIdleWaitNs,
                           [this] { return stopping_ || paired_ || !requests_.empty(); });
    }
  }
}

}  // namespace ml2rec
