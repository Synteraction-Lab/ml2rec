// Tells a core thread to end, and lets it wait for that with a timeout.
#pragma once

#include <pthread.h>

#include <cstdint>
#include <mutex>

namespace ml2rec {

class StopEvent {
 public:
  StopEvent();
  ~StopEvent();
  StopEvent(const StopEvent&) = delete;
  StopEvent& operator=(const StopEvent&) = delete;

  void set();
  bool isSet();
  // Waits until set() or for the time given, on the clock of monotonicNs(). Returns isSet().
  bool waitForNs(int64_t ns);

 private:
  std::mutex mutex_;
  pthread_cond_t cv_;
  bool set_ = false;
};

}  // namespace ml2rec
