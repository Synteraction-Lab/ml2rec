// A condition variable whose timed waits run on CLOCK_MONOTONIC. Those of libc++ run on the wall clock
// before Android API 30, where a time correction stretches or cuts them.
#pragma once

#include <errno.h>
#include <pthread.h>
#include <time.h>

#include <cstdint>
#include <mutex>

namespace ml2rec {

class MonotonicCondition {
 public:
  MonotonicCondition() {
#if defined(__APPLE__)
    pthread_cond_init(&cond_, nullptr);
#else
    pthread_condattr_t attributes;
    pthread_condattr_init(&attributes);
    pthread_condattr_setclock(&attributes, CLOCK_MONOTONIC);
    pthread_cond_init(&cond_, &attributes);
    pthread_condattr_destroy(&attributes);
#endif
  }
  ~MonotonicCondition() { pthread_cond_destroy(&cond_); }
  MonotonicCondition(const MonotonicCondition&) = delete;
  MonotonicCondition& operator=(const MonotonicCondition&) = delete;

  void notifyOne() { pthread_cond_signal(&cond_); }
  void notifyAll() { pthread_cond_broadcast(&cond_); }

  // Waits until the predicate holds or for the time given. Returns the predicate.
  template <typename Predicate>
  bool waitForNs(std::unique_lock<std::mutex>& lock, int64_t ns, Predicate predicate) {
    const int64_t endNs = nowNs() + ns;
    while (!predicate()) {
      if (!waitUntil(lock, endNs)) {
        return predicate();
      }
    }
    return true;
  }

 private:
  static int64_t nowNs() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
  }
  static timespec toTimespec(int64_t ns) {
    return {static_cast<time_t>(ns / 1000000000LL), static_cast<long>(ns % 1000000000LL)};
  }

  // False once the time has passed.
  bool waitUntil(std::unique_lock<std::mutex>& lock, int64_t endNs) {
    pthread_mutex_t* mutex = lock.mutex()->native_handle();
#if defined(__APPLE__)
    const int64_t left = endNs - nowNs();
    const timespec ts = toTimespec(left > 0 ? left : 0);
    return pthread_cond_timedwait_relative_np(&cond_, mutex, &ts) != ETIMEDOUT;
#else
    const timespec ts = toTimespec(endNs);
    return pthread_cond_timedwait(&cond_, mutex, &ts) != ETIMEDOUT;
#endif
  }

  pthread_cond_t cond_;
};

}  // namespace ml2rec
