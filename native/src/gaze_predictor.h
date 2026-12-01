// When to look for the next gaze sample: sleep until just before it can arrive, then poll.
//
// Looking too late only delays a sample, as long as the next one has not replaced it; so after a sample
// was missed it polls all the time for a while.
#pragma once

#include <cstdint>

#include "fixed_queue.h"

namespace ml2rec {

class GazePredictor {
 public:
  static constexpr int64_t kPeriodNs = 16666667;  // of ML2's tracker
  // The eye tracker keeps only its latest sample, and when that sample becomes available jitters by several
  // milliseconds. Polling at the tracker's own rate reads some samples twice and misses the next.
  static constexpr int64_t kPollNs = 2000000;

  // A new sample of this time was seen.
  void seen(int64_t sampleTNs, int64_t seenTNs);
  int64_t nextPoll(int64_t nowTNs);

 private:
  static constexpr size_t kMinLags = 8;
  static constexpr int64_t kGuardNs = 1000000;
  static constexpr int64_t kDistrustNs = 1000000000;

  FixedQueue<int64_t, 64> lags_;  // between a sample and when it was seen
  int64_t lastSampleTNs_ = 0;
  int64_t distrustUntilNs_ = 0;
};

}  // namespace ml2rec
