// Android's sensor event queues, on a looper of their own.
#include <android/looper.h>
#include <android/sensor.h>

#include <array>
#include <cstdint>
#include <cstdio>
#include <string>

#include "logging.h"
#include "sensor_platform.h"

namespace ml2rec {
namespace {

ASensorManager* manager() {
  static ASensorManager* m = [] {
    char package[256] = {};  // an app's process has its package's name
    if (FILE* f = std::fopen("/proc/self/cmdline", "r")) {
      std::fread(package, 1, sizeof(package) - 1, f);
      std::fclose(f);
    }
    return ASensorManager_getInstanceForPackage(package);
  }();
  return m;
}

SensorInfo infoOf(const ASensor* sensor) {
  return {ASensor_getName(sensor), ASensor_getVendor(sensor), ASensor_getType(sensor),
          ASensor_getMinDelay(sensor), ASensor_getResolution(sensor), sensor};
}

class AndroidSensorQueues : public SensorQueues {
 public:
  explicit AndroidSensorQueues(ALooper* looper) : looper_(looper) { ALooper_acquire(looper_); }
  ~AndroidSensorQueues() override {
    for (size_t i = 0; i < kMax; ++i) stop(i);
    ALooper_release(looper_);
  }

  bool start(size_t queue, const SensorInfo& info) override {
    Entry& e = entries_[queue];
    const int id = static_cast<int>(queue);
    e.queue = ASensorManager_createEventQueue(manager(), looper_, id, nullptr, nullptr);
    if (e.queue == nullptr) return false;
    e.sensor = static_cast<const ASensor*>(info.handle);
    e.type = info.type;
    const int status = ASensorEventQueue_registerSensor(e.queue, e.sensor, info.minDelayUs, 0);
    if (status < 0) {
      LOGW("cannot start %s: %d", info.name.c_str(), status);
      ASensorManager_destroyEventQueue(manager(), e.queue);
      e = {};
      return false;
    }
    return true;
  }

  void stop(size_t queue) override {
    Entry& e = entries_[queue];
    if (e.queue != nullptr) {
      ASensorEventQueue_disableSensor(e.queue, e.sensor);
      ASensorManager_destroyEventQueue(manager(), e.queue);
      e = {};
    }
  }

  int wait(int64_t ns) override {
    int events = 0;
    const int id = ALooper_pollOnce(static_cast<int>(ns / 1000000), nullptr, &events, nullptr);
    if (id < 0) return id == ALOOPER_POLL_ERROR ? kBroken : kNone;
    // A queue that the sensor service has closed reads as empty, and wakes the looper for ever.
    constexpr int kClosed = ALOOPER_EVENT_ERROR | ALOOPER_EVENT_HANGUP | ALOOPER_EVENT_INVALID;
    if ((events & kClosed) != 0) entries_[static_cast<size_t>(id)].closed = true;
    return id;
  }

  void wake() override { ALooper_wake(looper_); }

  int read(size_t queue, SensorSample* out, size_t capacity) override {
    Entry& e = entries_[queue];
    while (true) {
      std::array<ASensorEvent, 64> events;
      const size_t most = capacity < events.size() ? capacity : events.size();
      const ssize_t n = ASensorEventQueue_getEvents(e.queue, events.data(), most);
      if (n == -EAGAIN || n == 0) return e.closed ? -1 : 0;
      if (n < 0) return -1;
      int samples = 0;
      for (ssize_t i = 0; i < n; ++i) {
        if (events[i].type == e.type) {  // not, for example, the end of a flush
          out[samples++] = {events[i].timestamp, events[i].data[0], events[i].data[1],
                            events[i].data[2]};
        }
      }
      if (samples > 0) return samples;
    }
  }

 private:
  struct Entry {
    ASensorEventQueue* queue = nullptr;
    const ASensor* sensor = nullptr;
    int32_t type = 0;
    bool closed = false;
  };

  ALooper* looper_;
  std::array<Entry, kMax> entries_{};
};

}  // namespace

std::vector<SensorInfo> listSensors() {
  std::vector<SensorInfo> out;
  ASensorList sensors = nullptr;
  const int count =
      manager() != nullptr ? ASensorManager_getSensorList(manager(), &sensors) : 0;
  for (int i = 0; i < count; ++i) out.push_back(infoOf(sensors[i]));
  return out;
}

std::unique_ptr<SensorQueues> createSensorQueues() {
  ALooper* looper = ALooper_prepare(ALOOPER_PREPARE_ALLOW_NON_CALLBACKS);
  if (manager() == nullptr || looper == nullptr) return nullptr;
  return std::make_unique<AndroidSensorQueues>(looper);
}

}  // namespace ml2rec
