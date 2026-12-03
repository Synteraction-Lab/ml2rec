#include "frame_matcher.h"

#include <algorithm>

namespace ml2rec {

void FrameMatcher::settle(int64_t ptsUs) {
  if (settled_.full()) {
    forgottenUs_ = std::max(forgottenUs_, settled_.front());
  }
  settled_.push(ptsUs);
}

bool FrameMatcher::counted(int64_t ptsUs) {
  return settled_.remove(ptsUs) || ptsUs <= forgottenUs_;
}

void FrameMatcher::push(int64_t ptsUs, const FrameMeta& meta) {
  if (pending_.full()) {
    settle(pending_.front().ptsUs);  // the encoder has not produced the oldest yet, and may never
    pending_.pop();
    drop(1);
  }
  pending_.push({ptsUs, meta});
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
    if (counted(ptsUs)) {
      return;  // when its encoded frame was dropped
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
  if (counted(ptsUs)) {
    return false;  // when its metadata was pushed out
  }
  const auto find = [&] {
    while (!pending_.empty() && pending_.front().ptsUs < ptsUs) {
      pending_.pop();
      drop(1);
    }
    // Capture results arrive in PTS order; a later frame proves ptsUs will not arrive at front.
    return !pending_.empty() && pending_.front().ptsUs >= ptsUs;
  };
  if (!added_.waitForNs(lock, std::chrono::nanoseconds(timeout).count(), find) ||
      pending_.front().ptsUs > ptsUs) {
    counters_.framesIn++;
    drop(1);
    settle(ptsUs);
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
