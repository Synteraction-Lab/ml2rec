// MLTime, Magic Leap's own clock: Camera2's vendor tags and the IMU give it.
#pragma once

#include <cstdint>

namespace ml2rec {

// Loads MLTime / perception symbols off real-time callback threads before producers start.
void preloadMlPerception();

// Reads both clocks at once, so a recent time converts best. 0 if unavailable.
int64_t mlTimeToMonotonicNs(int64_t mlTime);

}  // namespace ml2rec
