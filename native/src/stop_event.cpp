#include "stop_event.h"

namespace ml2rec {

void StopEvent::set() {
  std::lock_guard<std::mutex> lock(mutex_);
  set_ = true;
  changed_.notifyAll();
}

void StopEvent::reset() {
  std::lock_guard<std::mutex> lock(mutex_);
  set_ = false;
}

bool StopEvent::waitForNs(int64_t ns) {
  std::unique_lock<std::mutex> lock(mutex_);
  return changed_.waitForNs(lock, ns, [this] { return set_; });
}

bool StopEvent::waitUntilNs(int64_t deadlineNs) {
  std::unique_lock<std::mutex> lock(mutex_);
  return changed_.waitUntilNs(lock, deadlineNs, [this] { return set_; });
}

}  // namespace ml2rec
