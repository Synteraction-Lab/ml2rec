// Tells a core thread to end, and lets it wait for that with a timeout.
#pragma once

#include <condition_variable>
#include <cstdint>
#include <mutex>

namespace ml2rec {

class StopEvent {
 public:
  void set();
  bool isSet();
  // Waits until set() or for the time given, on the clock of monotonicNs(). Returns isSet().
  bool waitForNs(int64_t ns);

 private:
  std::mutex mutex_;
  std::condition_variable cv_;
  bool set_ = false;
};

}  // namespace ml2rec
