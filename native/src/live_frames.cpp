#include "live_frames.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

#include "clock.h"
#include "logging.h"
#include "nv12.h"
#include "pose_worker.h"
#include "thread_guard.h"
#include "thread_name.h"

namespace ml2rec {
namespace {

// captured() signals without the mutex, so a signal can come just before the thread waits. It then
// looks again after this long at the latest.
constexpr int64_t kIdleWaitNs = 20000000;
constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();

Quatf multiply(const Quatf& a, const Quatf& b) {
  return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
          a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
          a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
          a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

Vec3f rotate(const Quatf& q, const Vec3f& v) {
  const Quatf p = multiply(multiply(q, {v.x, v.y, v.z, 0}), {-q.x, -q.y, -q.z, q.w});
  return {p.x, p.y, p.z};
}

// a * b: b's frame mapped by a.
Pose compose(const Pose& a, const Pose& b) {
  const Vec3f t = rotate(a.orientation, b.position);
  return {{a.position.x + t.x, a.position.y + t.y, a.position.z + t.z},
          multiply(a.orientation, b.orientation)};
}

Pose inverse(const Pose& a) {
  const Quatf q{-a.orientation.x, -a.orientation.y, -a.orientation.z, a.orientation.w};
  const Vec3f t = rotate(q, a.position);
  return {{-t.x, -t.y, -t.z}, q};
}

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

void LiveFrameRing::offerImage(const ml2rec_image_frame& image, int64_t arrivalTNs) {
  if (image.width != width_ || image.height != height_) {
    return;
  }
  const bool wanted = offered_++ % intervalFrames_ == 0;
  int slot;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    ++stats_.frames_in;
    if (!wanted) {
      return;
    }
    slot = pickSlot();
    if (slot < 0) {
      ++stats_.frames_skipped;
      return;
    }
    slots_[slot].state = State::kWriting;
  }
  Slot& s = slots_[slot];
  copyToNv12(image.plane_data, image.plane_row_stride, image.plane_pixel_stride, width_, height_,
             s.pixels.data(), width_, height_, image.pixel_format);
  std::lock_guard<std::mutex> lock(mutex_);
  const int64_t rawNs = image.raw_capture_time_ns;
  s.frame = {};
  s.frame.raw_capture_time_ns = rawNs;
  s.frame.arrival_t_ns = arrivalTNs;
  while (!results_.empty() && results_.front().raw_capture_time_ns < rawNs) {
    results_.pop();  // frames that were not copied
  }
  if (rawNs <= latestRawNs_) {
    s.state = State::kFree;  // a newer frame is out already
    ++stats_.frames_unmatched;
  } else if (!results_.empty() && results_.front().raw_capture_time_ns == rawNs) {
    const ml2rec_live_frame meta = results_.front();
    results_.pop();
    publish(slot, meta);
  } else {
    s.state = State::kAwaiting;
  }
}

void LiveFrameRing::addResult(const ml2rec_live_frame& meta) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (meta.raw_capture_time_ns <= latestRawNs_) {
    return;
  }
  for (size_t i = 0; i < slots_.size(); ++i) {
    if (slots_[i].state == State::kAwaiting &&
        slots_[i].frame.raw_capture_time_ns == meta.raw_capture_time_ns) {
      publish(i, meta);
      return;
    }
  }
  results_.push(meta);  // drops the oldest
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
  while (!results_.empty() && results_.front().raw_capture_time_ns <= latestRawNs_) {
    results_.pop();
  }
}

int LiveFrameRing::acquire(ml2rec_live_frame* out) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (latest_ < 0) {
    return ML2REC_ERR_STATE;
  }
  Slot& s = slots_[latest_];
  ++s.holds;
  *out = s.frame;
  return ML2REC_OK;
}

int LiveFrameRing::release(uint64_t lease) {
  std::lock_guard<std::mutex> lock(mutex_);
  const uint64_t slot = lease % kSlots;
  Slot& s = slots_[slot];
  if (s.holds == 0 || s.state != State::kReady || s.frame.lease != lease) {
    return ML2REC_ERR_INVALID_ARG;
  }
  --s.holds;
  return ML2REC_OK;
}

ml2rec_live_frame_stats LiveFrameRing::stats() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return stats_;
}

LiveFrames::LiveFrames(const VideoConfig& config)
    : cfg_(config), ring_(config.width, config.height, config.liveFrameIntervalFrames) {}

LiveFrames::~LiveFrames() {
  stopReader();
  stop();
}

void LiveFrames::start() {
  stopping_ = false;
  thread_ = std::thread([this] {
    guardThread("live frames", [this] { run(); }, [] {});
  });
}

int LiveFrames::startReader() {
  reader_ = createFrameReader(*this, cfg_);
  if (reader_ == nullptr || reader_->start(nullptr) != ML2REC_OK) {
    LOGW("live frames: the main camera's reader did not start");
    if (reader_ != nullptr) reader_->stop();
    reader_.reset();
    return ML2REC_ERR_DEVICE;
  }
  return ML2REC_OK;
}

void LiveFrames::stopReader() {
  if (reader_ != nullptr) {
    reader_->stop();
    reader_.reset();
  }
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
         "a capture result (%llu results lost)",
         static_cast<unsigned long long>(s.frames_in),
         static_cast<unsigned long long>(s.frames_published),
         static_cast<unsigned long long>(s.frames_skipped),
         static_cast<unsigned long long>(s.frames_unmatched),
         static_cast<unsigned long long>(requestsLost_.load()));
  }
}

void LiveFrames::captured(const FrameMeta& meta, uint64_t spaceEpoch) {
  if (stopping_ || !requests_.push({meta, spaceEpoch})) {
    requestsLost_.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  requested_.notifyOne();
}

void LiveFrames::onImage(const ml2rec_image_frame& image) {
  guardThread("live image", [&] { ring_.offerImage(image, monotonicNs()); }, [] {});
}

void LiveFrames::onReaderFailed() { LOGW("live frames: the main camera's reader failed"); }

void LiveFrames::run() {
  nameThread("ml2rec-live");
  Request r;
  while (!stopping_) {
    if (!requests_.pop(&r)) {
      std::unique_lock<std::mutex> lock(mutex_);
      requested_.waitForNs(lock, kIdleWaitNs, [this] { return stopping_ || !requests_.empty(); });
      continue;
    }
    FrameMeta& m = r.meta;
    if (m.captureMlTimeNs != 0) {
      // The runtime calls can stall: the app then gets its frames later, the recording is not touched.
      const FramePoses p = lookUpPoses(m.captureTNs, m.captureMlTimeNs, r.spaceEpoch);
      m.poseValid = p.cameraValid;
      m.position = p.cameraPosition;
      m.orientation = p.cameraOrientation;
      m.headInWorld = p.headInWorld;
      m.headInMlworld = p.headInMlworld;
    }
    ring_.addResult(liveFrameMeta(m));
  }
}

}  // namespace ml2rec
