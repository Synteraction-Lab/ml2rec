// What the platform provides for sensors that push their samples into an event queue.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace ml2rec {

struct SensorInfo {
  std::string name;
  std::string vendor;
  int32_t type = 0;
  int32_t minDelayUs = 0;
  float resolution = 0;
  const void* handle = nullptr;  // the platform's own
};

struct SensorSample {
  int64_t sensorTimeNs = 0;  // on the sensor's clock
  float x = 0;
  float y = 0;
  float z = 0;
};

// Every sensor of the device. Any thread.
std::vector<SensorInfo> listSensors();

// The queues of one thread, one for each sensor. All calls are for that thread, except wake().
class SensorQueues {
 public:
  static constexpr size_t kMax = 32;
  static constexpr int kNone = -1;
  static constexpr int kBroken = -2;

  virtual ~SensorQueues() = default;
  // Starts a sensor of listSensors() at its highest rate, into the queue given (below kMax).
  virtual bool start(size_t queue, const SensorInfo& sensor) = 0;
  virtual void stop(size_t queue) = 0;  // may have stopped already
  // Until there are samples, wake(), or the time given. Returns a queue to read, or kNone, or kBroken
  // if waiting does not work any more.
  virtual int wait(int64_t ns) = 0;
  virtual void wake() = 0;
  // The oldest samples of a queue, up to `capacity`. 0 if it is empty, negative if it is broken.
  virtual int read(size_t queue, SensorSample* out, size_t capacity) = 0;
};

// For the calling thread. Null if the platform has none.
std::unique_ptr<SensorQueues> createSensorQueues();

}  // namespace ml2rec
