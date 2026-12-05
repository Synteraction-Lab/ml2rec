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
// The override counts from this read of free storage on (0, the first, by default): 1 leaves the
// start's own check to statvfs.
extern std::atomic<int> overrideFromRead;
extern std::atomic<int> freeStorageReads;

struct Reset {
  ~Reset() {
    thermalStatus = 1;
    freeStorageOverride = kUseRealFreeStorage;
    overrideFromRead = 0;
    freeStorageReads = 0;
  }
};

}  // namespace fake_device_status
