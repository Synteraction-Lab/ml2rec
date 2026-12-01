// What the device says about itself. Android has it, the host does not, and the tests have a fake.
#pragma once

#include <cstdint>
#include <limits>

namespace ml2rec {

struct DeviceStatus {
  static constexpr float kUnknown = std::numeric_limits<float>::quiet_NaN();
  float batteryPercent = kUnknown;
  float batteryTemperatureDegC = kUnknown;
  float batteryVoltageV = kUnknown;
  float batteryCurrentA = kUnknown;  // into the battery; negative while it is used
  int32_t plugged = -1;              // Android's: 0 no, 1 charger, 2 USB; -1 unknown
  int32_t thermalStatus = -1;        // Android's: 0 none to 6 shutdown; -1 unknown
  int32_t dimmerLevel = -1;          // the global dimmer, 0 to 255; -1 unknown
};

// Takes a few milliseconds, in calls to other processes. What cannot be read stays unknown.
DeviceStatus readDeviceStatus();
// Free bytes where the file is; -1 if unknown.
int64_t freeStorageBytes(const char* path);

// The Java VM and an Android context, for readDeviceStatus(). Any thread that the VM knows.
void setAndroidContext(void* javaVm, void* context);

}  // namespace ml2rec
