#include "gaze_ring.h"

#include <algorithm>
#include <cmath>

namespace ml2rec {
namespace {

// Three samples of a 60 Hz tracker: a blink is not bridged.
constexpr int64_t kMaxGapNs = 50000000;

void mix(const float* a, const float* b, float w, float* out, int n) {
  for (int i = 0; i < n; ++i) out[i] = a[i] + (b[i] - a[i]) * w;
}

// Neighbouring directions are a few degrees apart, where this is as good as a turn at constant speed.
void mixDirections(const float* a, const float* b, float w, float* out) {
  mix(a, b, w, out, 3);
  const float length = std::sqrt(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
  for (int i = 0; i < 3 && length > 0; ++i) out[i] /= length;
}

}  // namespace

void GazeRing::add(const ml2rec_gaze_sample& sample, uint64_t spaceEpoch) {
  std::lock_guard<std::mutex> lock(mutex_);
  samples_[next_] = sample;
  epochs_[next_] = spaceEpoch;
  next_ = (next_ + 1) % kSize;
  if (count_ < kSize) ++count_;
}

void GazeRing::clear() {
  std::lock_guard<std::mutex> lock(mutex_);
  count_ = 0;
}

bool GazeRing::latest(ml2rec_gaze_sample* out) const {
  std::lock_guard<std::mutex> lock(mutex_);
  if (count_ == 0) {
    return false;
  }
  *out = before(0);
  return true;
}

bool GazeRing::at(int64_t tNs, ml2rec_gaze_sample* out) const {
  std::lock_guard<std::mutex> lock(mutex_);
  for (size_t i = 0; i < count_ && before(i).t_ns >= tNs; ++i) {
    const ml2rec_gaze_sample& b = before(i);
    if (b.t_ns == tNs) {
      *out = b;
      return (b.flags & ML2REC_GAZE_VALID) != 0;
    }
    if (i + 1 == count_ || before(i + 1).t_ns >= tNs) {
      continue;  // a sample at the time itself is the answer
    }
    const ml2rec_gaze_sample& a = before(i + 1);
    if (b.t_ns - a.t_ns > kMaxGapNs || (a.flags & b.flags & ML2REC_GAZE_VALID) == 0) {
      return false;
    }
    const float w = static_cast<float>(tNs - a.t_ns) / static_cast<float>(b.t_ns - a.t_ns);
    out->t_ns = tNs;
    mix(a.origin_in_head_m, b.origin_in_head_m, w, out->origin_in_head_m, 3);
    mixDirections(a.direction_in_head, b.direction_in_head, w, out->direction_in_head);
    out->flags = a.flags & b.flags;
    if (epochs_[index(i + 1)] == epochs_[index(i)]) {
      mix(a.origin_in_world_m, b.origin_in_world_m, w, out->origin_in_world_m, 3);
      mixDirections(a.direction_in_world, b.direction_in_world, w, out->direction_in_world);
    } else {
      std::fill(out->origin_in_world_m, out->origin_in_world_m + 3, 0.0f);
      std::fill(out->direction_in_world, out->direction_in_world + 3, 0.0f);
      out->flags &= ~static_cast<uint32_t>(ML2REC_GAZE_IN_WORLD_VALID);
    }
    mix(a.openness, b.openness, w, out->openness, 2);
    mix(a.pupil_diameter, b.pupil_diameter, w, out->pupil_diameter, 2);
    out->confidence = a.confidence < b.confidence ? a.confidence : b.confidence;
    return true;
  }
  return false;
}

}  // namespace ml2rec
