#include "fake_sensors.h"

#include <array>
#include <atomic>
#include <cmath>
#include <mutex>
#include <optional>
#include <stdexcept>

#include "clock.h"
#include "ml_time.h"
#include "sensor_platform.h"
#include "stop_event.h"

namespace fake_sensors {
namespace {

constexpr std::array<int64_t, 6> kParts = {0, 8, 12, 4, 20, 16};  // where a batch is cut in two

std::mutex gMutex;
std::optional<Options> gOptions;  // set while the fakes are installed
int64_t gStartNs = 0;
std::vector<std::string> gStarted;
std::atomic<int> gRunning{0};
std::atomic<int> gViolations{0};
std::atomic<int> gWaits{0};

Options options() {
  std::lock_guard<std::mutex> lock(gMutex);
  return gOptions.value_or(Options{});
}

bool installed() {
  std::lock_guard<std::mutex> lock(gMutex);
  return gOptions.has_value();
}

class Queues : public ml2rec::SensorQueues {
 public:
  ~Queues() override {
    for (size_t i = 0; i < kMax; ++i) stop(i);
  }

  bool start(size_t queue, const ml2rec::SensorInfo& sensor) override {
    if (sensor.name.find("Headset") == std::string::npos || queue >= kMax) ++gViolations;
    if (sensor.name == options_.cannotStart) return false;
    Queue& q = queues_[queue];
    q.name = sensor.name;
    q.type = sensor.type;
    q.firstNs = ml2rec::monotonicNs();
    q.next = 0;
    ++gRunning;
    std::lock_guard<std::mutex> lock(gMutex);
    gStarted.push_back(sensor.name);
    return true;
  }

  void stop(size_t queue) override {
    if (!queues_[queue].name.empty()) --gRunning;
    queues_[queue] = {};
  }

  int wait(int64_t ns) override {
    ++gWaits;
    if (options_.waitBreaks) return kBroken;
    if (options_.waitThrows) throw std::runtime_error("wait");
    const int64_t until = ml2rec::monotonicNs() + ns;
    while (true) {
      const int64_t now = ml2rec::monotonicNs();
      int64_t next = until;
      const int ready = readyAt(now, until, &next);
      if (ready != kNone || now >= until) return ready;
      if (wake_.waitForNs(next - now)) {
        wake_.reset();
        return kNone;
      }
    }
  }

  void wake() override { wake_.set(); }

  int read(size_t queue, ml2rec::SensorSample* out, size_t capacity) override {
    Queue& q = queues_[queue];
    if (q.name.empty()) {
      ++gViolations;
      return -1;
    }
    const int64_t now = ml2rec::monotonicNs();
    if (arrivalNs(q) > now) return 0;
    if (q.name == options_.breaks) return -1;
    size_t n = 0;
    do {
      const int64_t i = q.next == 551 && q.name == options_.repeats ? 300 : q.next;
      const int64_t tNs = timeOf(q, i);
      if (options_.gives(q.name, tNs)) {
        out[n++] = {sensorTimeNs(tNs), queueMark(queue, i), indexMark(i), gravity(q.type, i)};
      }
      ++q.next;
    } while (n < capacity && q.next % kBatch != 0 &&
             q.next % kBatch != kParts[q.next / kBatch % kParts.size()]);
    return n > 0 ? static_cast<int>(n) : read(queue, out, capacity);
  }

 private:
  struct Queue {
    std::string name;
    int32_t type = 0;
    int64_t firstNs = 0;
    int64_t next = 0;
  };

  static int64_t timeOf(const Queue& q, int64_t i) {
    return q.firstNs + std::llround(static_cast<double>(i + 1) * 1e9 / kRateHz);
  }
  int64_t arrivalNs(const Queue& q) const {
    const int64_t newest = timeOf(q, q.next - q.next % kBatch + kBatch - 1);
    return newest + options_.delayNs(newest);
  }
  int readyAt(int64_t now, int64_t until, int64_t* next) const {
    int ready = kNone;
    for (size_t i = 0; i < kMax; ++i) {
      if (queues_[i].name.empty()) continue;
      const int64_t at = arrivalNs(queues_[i]);
      if (at <= now - (now < until ? options_.wakeDelayNs : 0)) ready = static_cast<int>(i);
      if (at + options_.wakeDelayNs < *next) *next = at + options_.wakeDelayNs;
    }
    return ready;
  }

  const Options options_ = options();
  std::array<Queue, kMax> queues_{};
  ml2rec::StopEvent wake_;
};

}  // namespace

Install::Install(const Options& o) {
  std::lock_guard<std::mutex> lock(gMutex);
  gOptions = o;
  gStartNs = ml2rec::monotonicNs();
  gStarted.clear();
  gRunning = 0;
  gViolations = 0;
  gWaits = 0;
}

Install::~Install() {
  std::lock_guard<std::mutex> lock(gMutex);
  gOptions.reset();
}

std::vector<std::string> started() {
  std::lock_guard<std::mutex> lock(gMutex);
  return gStarted;
}
int running() { return gRunning; }
int violations() { return gViolations; }
int waits() { return gWaits; }

float queueMark(size_t queue, int64_t sample) {
  return static_cast<float>(queue) + 0.25f * static_cast<float>(sample % 2);
}
float indexMark(int64_t sample) { return static_cast<float>(sample % 4096) / 4096; }
float gravity(int32_t type, int64_t sample) {
  return (type == 1 ? 9.75f : 0.0f) + 0.0625f * static_cast<float>(sample % 3);
}

int64_t sensorTimeNs(int64_t tNs) {
  const Options o = options();
  return tNs + o.clockOffsetNs +
         std::llround(static_cast<double>(tNs - gStartNs) * o.clockDriftPpm * 1e-6);
}

}  // namespace fake_sensors

namespace ml2rec {

// As Magic Leap's: the difference of the two clocks now.
int64_t mlTimeToMonotonicNs(int64_t mlTime) {
  if (!fake_sensors::installed() || fake_sensors::options().clockUnavailable) return 0;
  const int64_t now = monotonicNs();
  return mlTime - (fake_sensors::sensorTimeNs(now) - now);
}

std::vector<SensorInfo> listSensors() {
  if (!fake_sensors::installed()) return {};
  const fake_sensors::Options o = fake_sensors::options();
  std::vector<SensorInfo> out;
  for (const char* unit : {"Compute Pack", "Headset Right", "Headset Left"}) {
    for (const auto& [kind, type] : {std::pair<const char*, int32_t>{"Accelerometer", 1},
                                     std::pair<const char*, int32_t>{"Gyroscope", 4}}) {
      const std::string name = std::string(unit) + " " + kind + " Sensor";
      if (name != o.missing) {
        out.push_back({name, "Invensense", name == o.sameNameType ? 99 : type, 1000, 0.5f});
      }
    }
  }
  return out;
}

std::unique_ptr<SensorQueues> createSensorQueues() {
  return std::make_unique<fake_sensors::Queues>();
}

}  // namespace ml2rec
