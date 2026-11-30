#include "stop_event.h"

#include <errno.h>

#include "clock.h"

namespace ml2rec {

// libc++'s condition_variable::wait_for waits on the wall clock before Android API 30, where a time
// correction stretches or cuts a wait.
StopEvent::StopEvent() {
#if defined(__APPLE__)
  pthread_cond_init(&cv_, nullptr);
#else
  pthread_condattr_t attributes;
  pthread_condattr_init(&attributes);
  pthread_condattr_setclock(&attributes, CLOCK_MONOTONIC);
  pthread_cond_init(&cv_, &attributes);
  pthread_condattr_destroy(&attributes);
#endif
}

StopEvent::~StopEvent() { pthread_cond_destroy(&cv_); }

void StopEvent::set() {
  std::lock_guard<std::mutex> lock(mutex_);
  set_ = true;
  pthread_cond_broadcast(&cv_);
}

bool StopEvent::isSet() {
  std::lock_guard<std::mutex> lock(mutex_);
  return set_;
}

bool StopEvent::waitForNs(int64_t ns) {
  const int64_t endNs = monotonicNs() + ns;
  std::unique_lock<std::mutex> lock(mutex_);
  int status = 0;
  while (!set_ && status != ETIMEDOUT) {
#if defined(__APPLE__)
    const int64_t left = endNs - monotonicNs();
    if (left <= 0) break;
    const timespec ts{static_cast<time_t>(left / 1000000000LL), static_cast<long>(left % 1000000000LL)};
    status = pthread_cond_timedwait_relative_np(&cv_, mutex_.native_handle(), &ts);
#else
    const timespec ts{static_cast<time_t>(endNs / 1000000000LL), static_cast<long>(endNs % 1000000000LL)};
    status = pthread_cond_timedwait(&cv_, mutex_.native_handle(), &ts);
#endif
  }
  return set_;
}

}  // namespace ml2rec
