// The thread that reads what has to be polled. It sleeps until a stream asks to be called.
#pragma once

#include <cstdint>
#include <limits>
#include <thread>
#include <vector>

#include "stop_event.h"

namespace ml2rec {

// The moment of a wake. A stream reads OpenXR for this generation only, so it cannot mix the times of
// two OpenXR sessions.
struct SampleTime {
  static SampleTime now();

  int64_t tNs = 0;
  int64_t xrTime = 0;
  uint64_t generation = 0;
};

// A stream that the sampler reads.
class Sampled {
 public:
  // Not a time of its own: whenever the sampler wakes.
  static constexpr int64_t kWithAnyWake = std::numeric_limits<int64_t>::max();

  virtual ~Sampled() = default;
  // Sampler thread. Reads and writes what is new. Returns the time (t_ns) to be called next.
  virtual int64_t sample(const SampleTime& now) = 0;
  // sample() threw, and is not called again.
  virtual void sampleFailed() = 0;
};

class Sampler {
 public:
  ~Sampler() { stop(); }

  // Before start().
  void add(Sampled* stream) { streams_.push_back({stream, 0}); }
  // Does nothing without streams. May follow a stop().
  void start();
  // Joins the thread, then releases the eye tracker.
  void stop();

  // It never sleeps longer, so a wrong time from one stream costs the others little.
  static constexpr int64_t kMaxSleepNs = 10000000;

 private:
  struct Entry {
    Sampled* stream;
    int64_t dueNs;
  };
  void run();

  std::vector<Entry> streams_;
  StopEvent stop_;
  std::thread thread_;
};

}  // namespace ml2rec
