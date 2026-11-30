#include "writer_backlog.h"

#include <algorithm>
#include <utility>

#include "clock.h"

namespace ml2rec {

WriterBacklog::WriterBacklog(BacklogLimits limits, int64_t holdNs,
                             std::function<uint64_t()> queueBytes)
    : limits_(limits), holdNs_(holdNs), queueBytes_(std::move(queueBytes)) {}

int64_t WriterBacklog::cutoffNs() const { return monotonicNs() - holdNs_; }

uint64_t WriterBacklog::addedBy(int64_t tNs) const {
  uint64_t added = 0;
  for (const Mark& mark : marks_) {
    if (mark.tNs <= tNs) added = std::max(added, mark.added);
  }
  return added;
}

void WriterBacklog::update() {
  const int64_t now = monotonicNs();
  std::lock_guard<std::mutex> lock(mutex_);
  const Mark& last = marks_[(next_ + marks_.size() - 1) % marks_.size()];
  if (now - last.tNs >= kMarkNs) {
    marks_[next_] = {now, added_.load()};
    next_ = (next_ + 1) % marks_.size();
  }
  const uint64_t due = addedBy(now - holdNs_);
  bytes_ = (due > collected_ ? due - collected_ : 0) + queueBytes_();
}

void WriterBacklog::collecting(int64_t cutoffNs) {
  std::lock_guard<std::mutex> lock(mutex_);
  collected_ = std::max(collected_, addedBy(cutoffNs));
}

}  // namespace ml2rec
