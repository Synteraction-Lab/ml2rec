#include "stop_event.h"

#include <chrono>

namespace ml2rec {

void StopEvent::set() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    set_ = true;
  }
  cv_.notify_all();
}

bool StopEvent::isSet() {
  std::lock_guard<std::mutex> lock(mutex_);
  return set_;
}

bool StopEvent::waitForNs(int64_t ns) {
  std::unique_lock<std::mutex> lock(mutex_);
  return cv_.wait_for(lock, std::chrono::nanoseconds(ns), [this] { return set_; });
}

}  // namespace ml2rec
