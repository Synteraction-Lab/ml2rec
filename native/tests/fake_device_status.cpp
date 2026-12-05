// The device status that the test core reads.
#include "fake_device_status.h"

#include <sys/statvfs.h>

#include <algorithm>
#include <limits>
#include <string>

namespace fake_device_status {

std::atomic<int> reads{0};
std::atomic<int32_t> thermalStatus{1};
std::atomic<int64_t> freeStorageOverride{kUseRealFreeStorage};
std::atomic<int> overrideFromRead{0};
std::atomic<int> freeStorageReads{0};

}  // namespace fake_device_status

namespace ml2rec {
namespace {

int64_t statvfsFreeBytes(const char* path) {
  struct statvfs s {};
  if (statvfs(path, &s) != 0) return -1;
  const uint64_t bytes = static_cast<uint64_t>(s.f_bavail) * static_cast<uint64_t>(s.f_frsize);
  return static_cast<int64_t>(
      std::min<uint64_t>(bytes, static_cast<uint64_t>(std::numeric_limits<int64_t>::max())));
}

}  // namespace

DeviceStatus readDeviceStatus() {
  const int n = fake_device_status::reads++;
  DeviceStatus s;
  s.batteryPercent = 90.0f - static_cast<float>(n);
  s.batteryTemperatureDegC = 30.5f;
  s.batteryVoltageV = 8.5f;
  s.batteryCurrentA = -0.5f;
  s.plugged = 2;
  s.thermalStatus = fake_device_status::thermalStatus.load();
  return s;  // the dimmer is unknown
}

int64_t freeStorageBytes(const char* path) {
  const int64_t forced = fake_device_status::freeStorageOverride.load();
  const bool overridden =
      fake_device_status::freeStorageReads++ >= fake_device_status::overrideFromRead;
  if (forced != fake_device_status::kUseRealFreeStorage && overridden) return forced;
  if (path == nullptr || path[0] == '\0') return -1;
  const int64_t direct = statvfsFreeBytes(path);
  if (direct >= 0) return direct;
  const std::string p(path);
  const size_t slash = p.find_last_of('/');
  const std::string dir =
      slash == std::string::npos ? "." : (slash == 0 ? "/" : p.substr(0, slash));
  return statvfsFreeBytes(dir.c_str());
}

void setAndroidContext(void*, void*) {}

}  // namespace ml2rec
