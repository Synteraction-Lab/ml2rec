#include "writer_backlog.h"

#include <algorithm>
#include <utility>

#include "clock.h"

namespace ml2rec {

WriterBacklog::WriterBacklog(BacklogLimits limits, int64_t holdNs,
                             std::function<uint64_t()> queueBytes)
    : limits_(limits), holdNs_(holdNs), queueBytes_(std::move(queueBytes)) {}

uint64_t WriterBacklog::addedBy(int64_t tNs) {
  uint64_t added = 0;
  for (size_t i = 0; i < marks_.size() && marks_[i].tNs <= tNs; ++i) {
    added = marks_[i].added;
  }
  return added;
}

void WriterBacklog::update() {
  const int64_t now = monotonicNs();
  std::lock_guard<std::mutex> lock(mutex_);
  if (marks_.empty() || now - marks_[marks_.size() - 1].tNs >= kMarkNs) {
    marks_.push({now, added_.load()});
  }
  const uint64_t due = addedBy(now - holdNs_);
  bytes_ = (due > collected_ ? due - collected_ : 0) + queueBytes_();
}

int64_t WriterBacklog::collect() {
  const int64_t cutoffNs = monotonicNs() - holdNs_;
  std::lock_guard<std::mutex> lock(mutex_);
  collected_ = std::max(collected_, addedBy(cutoffNs));
  return cutoffNs;
}

}  // namespace ml2rec
