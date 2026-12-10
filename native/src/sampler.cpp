#include "sampler.h"

#include <algorithm>
#include <limits>

#include "clock.h"
#include "thread_guard.h"
#include "thread_name.h"
#include "xr_reader.h"

namespace ml2rec {
namespace {

constexpr int64_t kMinSleepNs = 500000;
constexpr int64_t kNever = Sampled::kWithAnyWake - 1;

}  // namespace

SampleTime SampleTime::now() {
  XrReader& xr = XrReader::get();
  SampleTime now;
  now.generation = xr.generation();
  now.tNs = monotonicNs();
  now.xrTime = xr.monotonicNsToXrTime(now.tNs);
  return now;
}

void Sampler::start() {
  if (!streams_.empty()) {
    stop_.reset();
    thread_ = std::thread([this] {
      guardThread("sampler", [this] { run(); },
                  [this] {
                    for (Entry& entry : streams_) entry.stream->sampleFailed();
                  });
    });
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
  int64_t deadlineNs = 0;
  do {
    const SampleTime now = SampleTime::now();
    int64_t nextNs = now.tNs + kMaxSleepNs;
    if (now.xrTime > 0) {  // OpenXR is ready
      for (Entry& entry : streams_) {
        if (entry.dueNs <= now.tNs || entry.dueNs == Sampled::kWithAnyWake) {
          guardThread("sample", [&] { entry.dueNs = entry.stream->sample(now); },
                      [&] {
                        entry.stream->sampleFailed();
                        entry.dueNs = kNever;
                      });
        }
        nextNs = std::min(nextNs, entry.dueNs);
      }
    }
    const int64_t nowNs = monotonicNs();
    const int64_t minDeadlineNs = nowNs > std::numeric_limits<int64_t>::max() - kMinSleepNs
                                      ? std::numeric_limits<int64_t>::max()
                                      : nowNs + kMinSleepNs;
    deadlineNs = std::max(nextNs, minDeadlineNs);
  } while (!stop_.waitUntilNs(deadlineNs));
}

}  // namespace ml2rec
