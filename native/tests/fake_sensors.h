// Fake headset sensors for host tests, in place of Android's sensor queues. They run on the core's
// clock, so a test's ManualClock drives them. Samples come 24 at a time, in one or two parts. The compute pack has sensors of the same types, and
// starting one, as reading a queue that was not started, is counted as a violation.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace fake_sensors {

constexpr double kRateHz = 1024;
constexpr int kBatch = 24;

struct Options {
  // MLTime, which the sensors give: ahead of the monotonic clock by this much at the start, and faster.
  int64_t clockOffsetNs = 37000000000LL;
  double clockDriftPpm = 0;
  // Samples of a batch arrive this long after its newest one. Given the monotonic time.
  std::function<int64_t(int64_t)> delayNs = [](int64_t) { return 2000000; };
  bool clockUnavailable = false;
  // Whether a sensor gives its samples. Given its name and the monotonic time.
  std::function<bool(const std::string&, int64_t)> gives = [](const std::string&, int64_t) {
    return true;
  };
  int64_t wakeDelayNs = 0;     // a wait ends this long after samples arrived
  std::string missing;         // a sensor the device does not have
  std::string cannotStart;     // one whose start fails
  std::string breaks;          // one whose queue breaks with its first samples
  bool waitBreaks = false;     // waiting fails
  bool waitThrows = false;
  std::string sameNameType;    // a sensor of that name has another type
  std::string repeats;         // one that gives its sample 300 again in place of its sample 551, the last of a batch
};

// Installs the fakes while in scope.
class Install {
 public:
  explicit Install(const Options& options = {});
  ~Install();
};

// The sensors started, in order, and how many are running.
std::vector<std::string> started();
int running();
int violations();
// Times the sensors' thread waited.
int waits();
// The values of a sample: they vary, as real ones do, and tell the queue and the sample.
float queueMark(size_t queue, int64_t sample);
float indexMark(int64_t sample);
float gravity(int32_t type, int64_t sample);

// The sensor time at a monotonic time.
int64_t sensorTimeNs(int64_t tNs);

}  // namespace fake_sensors
