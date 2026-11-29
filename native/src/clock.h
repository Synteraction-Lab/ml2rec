#pragma once

#include <time.h>

#include <cstdint>

namespace ml2rec {

int64_t monotonicNs();
int64_t boottimeNs();
int64_t realtimeNs();

inline int64_t timespecToNs(const timespec& ts) {
  return static_cast<int64_t>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
}
// With the offset between the clocks now: right as long as the device did not sleep since.
inline int64_t boottimeToMonotonicNs(int64_t boottime) {
  return boottime - (boottimeNs() - monotonicNs());
}
inline double nsToSeconds(int64_t t_ns) { return static_cast<double>(t_ns) * 1e-9; }

}  // namespace ml2rec
