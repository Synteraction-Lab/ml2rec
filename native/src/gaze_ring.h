// The gaze samples of the last two seconds, for the app.
#pragma once

#include <array>
#include <mutex>

#include "ml2rec/ml2rec.h"

namespace ml2rec {

class GazeRing {
 public:
  // In time order.
  void add(const ml2rec_gaze_sample& sample);
  void clear();
  // False if there is none.
  bool latest(ml2rec_gaze_sample* out) const;
  // Between the samples around the time. False if one is missing or not valid, or they are too far apart.
  bool at(int64_t tNs, ml2rec_gaze_sample* out) const;

 private:
  static constexpr size_t kSize = 128;
  // i: how many samples before the newest.
  const ml2rec_gaze_sample& before(size_t i) const { return samples_[(next_ + kSize - 1 - i) % kSize]; }

  mutable std::mutex mutex_;  // held for a copy only
  std::array<ml2rec_gaze_sample, kSize> samples_{};
  size_t next_ = 0;
  size_t count_ = 0;
};

}  // namespace ml2rec
