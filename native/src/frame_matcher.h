// Pairs each encoded frame with the metadata of the capture it came from, and keeps a stream's
// counters balanced: once finish() has run, frames in = frames written + frames dropped.
#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <mutex>

#include "fixed_queue.h"
#include "monotonic_condition.h"
#include "recordable.h"
#include "video_stream.h"

namespace ml2rec {

class FrameMatcher {
 public:
  explicit FrameMatcher(StreamCounters& counters) : counters_(counters) {}

  // Metadata of a captured frame that the caller has already counted as in.
  void add(int64_t ptsUs, const FrameMeta& meta);
  // A camera's capture result: counts the frame, then add().
  void captured(int64_t ptsUs, const FrameMeta& meta);
  // A frame the camera started but could not deliver.
  void lost();

  // Finds the metadata of an encoded frame, waiting up to `timeout` for it. Frames captured before
  // it were skipped by the encoder and count as dropped. Without metadata the frame cannot be
  // stamped: it counts as in and dropped, and false is returned.
  bool take(int64_t ptsUs, FrameMeta* out, std::chrono::milliseconds timeout);

  // No more encoded frames will come: what is still waiting was dropped.
  void finish();

 private:
  struct Pending {
    int64_t ptsUs = 0;
    FrameMeta meta;
  };
  void push(int64_t ptsUs, const FrameMeta& meta);
  void drop(size_t n) { counters_.framesDropped += n; }

  StreamCounters& counters_;
  std::mutex mutex_;
  MonotonicCondition added_;
  // Fixed: frames are added on camera callback threads, which must not allocate.
  FixedQueue<Pending, 256> pending_;
  FixedQueue<int64_t, 64> unmatched_;  // frames take() gave up on; their results may still arrive
};

}  // namespace ml2rec
