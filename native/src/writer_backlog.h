// How many bytes wait for the file's writer although they are due, and which streams may still add to
// them. The writer holds records for a while on purpose, to sort late ones in; those do not count.
//
// VRS counts a record only once its writer thread has collected it, and while a write stalls that thread
// collects nothing. So what is due but not collected is counted here.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>

#include "fixed_queue.h"

namespace ml2rec {

// Which streams are dropped first. Video is most of the bytes; the small streams go on writing until
// the second limit. The video held when the first is reached still comes due, so the second has to be
// higher by more than that.
struct BacklogLimits {
  uint64_t videoBytes = 256ull << 20;
  uint64_t smallBytes = 320ull << 20;
};

class WriterBacklog {
 public:
  // `queueBytes`: the bytes of the records the writer has collected and not written.
  WriterBacklog(BacklogLimits limits, int64_t holdNs, std::function<uint64_t()> queueBytes);

  // Any thread; never waits. As of the last update().
  bool videoMayWrite() const { return bytes_.load() <= limits_.videoBytes; }
  bool smallMayWrite() const { return bytes_.load() <= limits_.smallBytes; }
  uint64_t bytes() const { return bytes_.load(); }
  uint64_t videoLimitBytes() const { return limits_.videoBytes; }
  // A record was handed to the writer. Any thread; never waits.
  void added(uint64_t bytes) { added_.fetch_add(bytes); }

  // Measures the backlog. Called about once a second, and for every video frame; not on a thread that
  // must not wait.
  void update();
  // The writer collects the records up to the time returned now.
  int64_t collect();

 private:
  // What had been added by a time. A record's time is close to when it is added, so this tells how much
  // is older than any recent time.
  struct Mark {
    int64_t tNs = 0;
    uint64_t added = 0;
  };
  static constexpr int64_t kMarkNs = 50000000;
  uint64_t addedBy(int64_t tNs);  // holds mutex_

  const BacklogLimits limits_;
  const int64_t holdNs_;
  const std::function<uint64_t()> queueBytes_;
  std::atomic<uint64_t> added_{0};
  std::atomic<uint64_t> bytes_{0};
  std::mutex mutex_;
  FixedQueue<Mark, 64> marks_;  // covers the hold
  uint64_t collected_ = 0;
};

}  // namespace ml2rec
