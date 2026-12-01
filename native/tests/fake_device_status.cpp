// The device status that the test core reads.
#include "fake_device_status.h"

namespace fake_device_status {

std::atomic<int> reads{0};

}  // namespace fake_device_status

namespace ml2rec {

DeviceStatus readDeviceStatus() {
  const int n = fake_device_status::reads++;
  DeviceStatus s;
  s.batteryPercent = 90.0f - static_cast<float>(n);
  s.batteryTemperatureDegC = 30.5f;
  s.batteryVoltageV = 8.5f;
  s.batteryCurrentA = -0.5f;
  s.plugged = 2;
  s.thermalStatus = 1;
  return s;  // the dimmer is unknown
}
void setAndroidContext(void*, void*) {}

}  // namespace ml2rec
