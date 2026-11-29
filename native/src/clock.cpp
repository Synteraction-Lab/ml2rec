#include "clock.h"

namespace ml2rec {
namespace {

int64_t readClock(clockid_t id) {
  timespec ts{};
  clock_gettime(id, &ts);
  return timespecToNs(ts);
}

}  // namespace

int64_t monotonicNs() { return readClock(CLOCK_MONOTONIC); }

int64_t boottimeNs() {
#if defined(CLOCK_BOOTTIME)
  return readClock(CLOCK_BOOTTIME);
#else
  // macOS has no BOOTTIME; host builds are for tests only.
  return readClock(CLOCK_MONOTONIC);
#endif
}

int64_t realtimeNs() { return readClock(CLOCK_REALTIME); }

}  // namespace ml2rec
