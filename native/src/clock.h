#pragma once

#include <cstdint>

namespace ml2rec {

int64_t monotonicNs();
int64_t boottimeNs();
int64_t realtimeNs();

inline double nsToSeconds(int64_t t_ns) { return static_cast<double>(t_ns) * 1e-9; }

}  // namespace ml2rec
