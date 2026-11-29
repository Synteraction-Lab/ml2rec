#include "frame_matcher.h"

#include <algorithm>

namespace ml2rec {
namespace {

constexpr size_t kMaxPending = 256;
constexpr size_t kMaxUnmatched = 64;

}  // namespace

void FrameMatcher::add(int64_t ptsUs, const FrameMeta& meta) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (pending_.size() >= kMaxPending) {
      pending_.pop_front();  // the encoder never produced it
      drop(1);
    }
    pending_.push_back({ptsUs, meta});
  }
  cv_.notify_one();
}

void FrameMatcher::captured(int64_t ptsUs, const FrameMeta& meta) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto late = std::find(unmatched_.begin(), unmatched_.end(), ptsUs);
    if (late != unmatched_.end()) {
      unmatched_.erase(late);  // already counted when its encoded frame was dropped
      return;
    }
  }
  counters_.framesIn++;
  add(ptsUs, meta);
}

void FrameMatcher::lost() {
  counters_.framesIn++;
  drop(1);
}

bool FrameMatcher::take(int64_t ptsUs, FrameMeta* out, std::chrono::milliseconds timeout) {
  std::unique_lock<std::mutex> lock(mutex_);
  const auto find = [&] {
    while (!pending_.empty() && pending_.front().ptsUs < ptsUs) {
      pending_.pop_front();
      drop(1);
    }
    return !pending_.empty() && pending_.front().ptsUs == ptsUs;
  };
  if (!cv_.wait_for(lock, timeout, find)) {
    counters_.framesIn++;
    drop(1);
    if (unmatched_.size() >= kMaxUnmatched) {
      unmatched_.pop_front();
    }
    unmatched_.push_back(ptsUs);
    return false;
  }
  *out = pending_.front().meta;
  pending_.pop_front();
  return true;
}

void FrameMatcher::finish() {
  std::lock_guard<std::mutex> lock(mutex_);
  drop(pending_.size());
  pending_.clear();
}

}  // namespace ml2rec
