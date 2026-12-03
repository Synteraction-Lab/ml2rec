#pragma once

#include <atomic>
#include <cstdint>

#include "device_status.h"

namespace fake_device_status {

extern std::atomic<int> reads;
extern std::atomic<int32_t> thermalStatus;
// kUseRealFreeStorage delegates to statvfs; -1 returns unknown; >= 0 returns injected bytes.
constexpr int64_t kUseRealFreeStorage = -2;
extern std::atomic<int64_t> freeStorageOverride;

struct Reset {
  ~Reset() {
    thermalStatus = 1;
    freeStorageOverride = kUseRealFreeStorage;
  }
};

}  // namespace fake_device_status
