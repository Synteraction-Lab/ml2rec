#include "sampler.h"

#include <algorithm>

#include "clock.h"
#include "thread_name.h"
#include "xr_reader.h"

namespace ml2rec {
namespace {

constexpr int64_t kMinSleepNs = 500000;

}  // namespace

void Sampler::start() {
  if (!streams_.empty()) {
    stop_.reset();
    thread_ = std::thread([this] { run(); });
  }
}

void Sampler::stop() {
  stop_.set();
  if (thread_.joinable()) {
    thread_.join();
    XrReader::get().releaseEyeTracker();
  }
}

void Sampler::run() {
  nameThread("ml2rec-sampler");
  XrReader& xr = XrReader::get();
  int64_t sleepNs = 0;
  do {
    SampleTime now;
    now.generation = xr.generation();
    now.tNs = monotonicNs();
    now.xrTime = xr.monotonicNsToXrTime(now.tNs);
    int64_t nextNs = now.tNs + kMaxSleepNs;
    if (now.xrTime > 0) {  // OpenXR is ready
      for (Entry& entry : streams_) {
        if (entry.dueNs <= now.tNs || entry.dueNs == Sampled::kWithAnyWake) {
          entry.dueNs = entry.stream->sample(now);
        }
        nextNs = std::min(nextNs, entry.dueNs);
      }
    }
    sleepNs = std::max(nextNs - monotonicNs(), kMinSleepNs);
  } while (!stop_.waitForNs(sleepNs));
}

}  // namespace ml2rec
