#include "writer_backlog.h"

#include <algorithm>
#include <utility>

#include "clock.h"

namespace ml2rec {

WriterBacklog::WriterBacklog(BacklogLimits limits, int64_t holdNs,
                             std::function<uint64_t()> queueBytes)
    : limits_(limits), holdNs_(holdNs), queueBytes_(std::move(queueBytes)) {}

bool WriterBacklog::takeEventBytes(uint64_t bytes) {
  const uint64_t collected = eventsCollected_.load();
  if (eventsAdded_.load() - collected + bytes > limits_.eventBytes) {
    return false;
  }
  eventsAdded_.fetch_add(bytes);
  return true;
}

void WriterBacklog::mark(int64_t nowNs) {
  if (marks_.empty() || nowNs - marks_[marks_.size() - 1].tNs >= kMarkNs) {
    marks_.push({nowNs, added_.load(), eventsAdded_.load()});
  }
}

WriterBacklog::Mark WriterBacklog::addedBy(int64_t tNs) {
  Mark by;
  for (size_t i = 0; i < marks_.size() && marks_[i].tNs <= tNs; ++i) {
    by = marks_[i];
  }
  return by;
}

void WriterBacklog::update() {
  const int64_t now = monotonicNs();
  std::lock_guard<std::mutex> lock(mutex_);
  mark(now);
  const uint64_t due = addedBy(now - holdNs_).added;
  bytes_ = (due > collected_ ? due - collected_ : 0) + queueBytes_();
}

int64_t WriterBacklog::collect() {
  const int64_t now = monotonicNs();
  const int64_t cutoffNs = now - holdNs_;
  std::lock_guard<std::mutex> lock(mutex_);
  mark(now);  // the events' budget follows the writer, even when nothing calls update()
  const Mark by = addedBy(cutoffNs);
  collected_ = std::max(collected_, by.added);
  eventsCollected_ = std::max(eventsCollected_.load(), by.events);
  return cutoffNs;
}

}  // namespace ml2rec
