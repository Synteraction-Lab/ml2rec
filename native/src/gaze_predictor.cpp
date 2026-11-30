#include "gaze_predictor.h"

#include <algorithm>

namespace ml2rec {

void GazePredictor::seen(int64_t sampleTNs, int64_t seenTNs) {
  if (lastSampleTNs_ != 0 && sampleTNs - lastSampleTNs_ > kPeriodNs + kPeriodNs / 2) {
    distrustUntilNs_ = seenTNs + kDistrustNs;
    lags_.clear();
  }
  lastSampleTNs_ = sampleTNs;
  lags_.push(seenTNs - sampleTNs);
}

int64_t GazePredictor::nextPoll(int64_t nowTNs) {
  int64_t next = nowTNs + kPollNs;
  if (lags_.size() >= kMinLags && nowTNs >= distrustUntilNs_) {
    int64_t shortest = lags_[0];
    for (size_t i = 1; i < lags_.size(); ++i) shortest = std::min(shortest, lags_[i]);
    next = std::max(next, lastSampleTNs_ + kPeriodNs + shortest - kGuardNs);
  }
  return next;
}

}  // namespace ml2rec
