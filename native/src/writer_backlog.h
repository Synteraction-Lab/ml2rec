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
//
// Events pass both limits: the app is told whether each was recorded, and no later record replaces
// one. They have a budget of their own instead, for the event bytes the writer has not collected,
// held on purpose or due. 64 MiB holds a thousand events of the largest size, or an hour and a half
// of 10 events of 1 KB a second while the storage stalls; an app needs a few hundred KB.
struct BacklogLimits {
  uint64_t videoBytes = 256ull << 20;
  uint64_t smallBytes = 320ull << 20;
  uint64_t eventBytes = 64ull << 20;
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
  // Takes an event record's bytes from the events' budget, if they fit; added() follows. One thread
  // at a time; never waits.
  bool takeEventBytes(uint64_t bytes);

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
    uint64_t events = 0;  // of the bytes added, those of events
  };
  static constexpr int64_t kMarkNs = 50000000;
  void mark(int64_t nowNs);   // holds mutex_
  Mark addedBy(int64_t tNs);  // holds mutex_

  const BacklogLimits limits_;
  const int64_t holdNs_;
  const std::function<uint64_t()> queueBytes_;
  std::atomic<uint64_t> added_{0};
  std::atomic<uint64_t> eventsAdded_{0};
  std::atomic<uint64_t> eventsCollected_{0};
  std::atomic<uint64_t> bytes_{0};
  std::mutex mutex_;
  FixedQueue<Mark, 64> marks_;  // covers the hold
  uint64_t collected_ = 0;
};

}  // namespace ml2rec
