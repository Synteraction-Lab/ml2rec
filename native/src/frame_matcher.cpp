#include "frame_matcher.h"

namespace ml2rec {

void FrameMatcher::push(int64_t ptsUs, const FrameMeta& meta) {
  if (pending_.push({ptsUs, meta})) {
    drop(1);  // the encoder never produced the oldest
  }
}

void FrameMatcher::add(int64_t ptsUs, const FrameMeta& meta) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    push(ptsUs, meta);
  }
  added_.notifyOne();
}

void FrameMatcher::captured(int64_t ptsUs, const FrameMeta& meta) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (unmatched_.remove(ptsUs)) {
      return;  // already counted when its encoded frame was dropped
    }
    counters_.framesIn++;
    push(ptsUs, meta);
  }
  added_.notifyOne();
}

void FrameMatcher::lost() {
  counters_.framesIn++;
  drop(1);
}

bool FrameMatcher::take(int64_t ptsUs, FrameMeta* out, std::chrono::milliseconds timeout) {
  std::unique_lock<std::mutex> lock(mutex_);
  const auto find = [&] {
    while (!pending_.empty() && pending_.front().ptsUs < ptsUs) {
      pending_.pop();
      drop(1);
    }
    return !pending_.empty() && pending_.front().ptsUs == ptsUs;
  };
  if (!added_.waitForNs(lock, std::chrono::nanoseconds(timeout).count(), find)) {
    counters_.framesIn++;
    drop(1);
    unmatched_.push(ptsUs);
    return false;
  }
  *out = pending_.front().meta;
  pending_.pop();
  return true;
}

void FrameMatcher::finish() {
  std::lock_guard<std::mutex> lock(mutex_);
  drop(pending_.size());
  pending_.clear();
}

}  // namespace ml2rec
