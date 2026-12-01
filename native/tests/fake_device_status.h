#pragma once

#include <atomic>

#include "device_status.h"

namespace fake_device_status {

extern std::atomic<int> reads;

}  // namespace fake_device_status
