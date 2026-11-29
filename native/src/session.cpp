#include "session.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <stdexcept>

#include "clock.h"
#include "thread_name.h"

namespace ml2rec {

namespace {

// Records stay in memory this long before the writer thread takes them, so late ones still land in
// time order.
constexpr double kWriteDelayS = 2.0;

}  // namespace

Session::Session() {
  tags_["device_type"] = "MagicLeap2";
  tags_["ml2rec_version"] = ml2rec_version_string();
  tags_["time_domain"] = "CLOCK_MONOTONIC";
}

// Waits for a stop on another thread.
Session::~Session() { stop(); }

int Session::setTag(const std::string& key, const std::string& value) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (state_ != State::kConfiguring) {
    return ML2REC_ERR_STATE;
  }
  tags_[key] = value;
  return ML2REC_OK;
}

int Session::start(const std::string& path) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (state_ != State::kConfiguring) {
    return ML2REC_ERR_STATE;
  }
  try {
    return startStreams(path);
  } catch (...) {
    // Half started: nothing may keep running, and it cannot be started again.
    state_ = State::kStopped;
    joinThreads();
    for (auto& s : streams_) {
      s->stop();
    }
    writer_.waitForFileClosed();
    throw;
  }
}

int Session::startStreams(const std::string& path) {
  unity_ = add<UnityFrameStream>();
  boottime_ = add<TimeSyncStream>("BOOTTIME");
  realtime_ = add<TimeSyncStream>("REALTIME");
  unityTime_ = add<TimeSyncStream>("UNITY_REALTIME");
  stats_ = add<StatsStream>();
  std::vector<std::string> labels;
  for (auto& s : streams_) {
    // Readers find a stream by its label.
    if (std::find(labels.begin(), labels.end(), s->label()) != labels.end()) {
      throw std::invalid_argument("two streams are labelled " + s->label());
    }
    labels.push_back(s->label());
  }
  stats_->setLabels(labels);

  const int64_t t0 = monotonicNs();
  for (auto& s : streams_) {
    s->setConfigTime(t0);
    writer_.addRecordable(s.get());
  }
  for (const auto& [key, value] : tags_) {
    writer_.setTag(key, value);
  }
  writer_.trackBackgroundThreadQueueByteSize();

  // Streams start before the file exists, so what they learn on start is in their configuration
  // records. Records made meanwhile wait in memory for the writer.
  int result = ML2REC_OK;
  for (auto& s : streams_) {
    const int st = s->start();
    if (st != ML2REC_OK && result == ML2REC_OK) {
      result = st;  // the session keeps running; the stream reports its failure in its stats
    }
  }
  const int status = writer_.createFileAsync(path);
  if (status != 0) {
    for (auto& s : streams_) {
      s->stop();
    }
    state_ = State::kStopped;
    return ML2REC_ERR_IO;
  }
  writer_.autoWriteRecordsAsync([] { return nsToSeconds(monotonicNs()) - kWriteDelayS; }, 0.5);
  state_ = State::kRunning;
  running_ = true;
  writeClockPairs();
  housekeeping_ = std::thread([this] { housekeeping(); });
  return result;
}

void Session::joinThreads() {
  running_ = false;
  wake_.notify_all();
  if (housekeeping_.joinable()) {
    housekeeping_.join();
  }
}

int Session::stop() {
  std::lock_guard<std::mutex> stopping(stopMutex_);
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (state_ != State::kRunning) {
      return ML2REC_ERR_STATE;
    }
    state_ = State::kStopped;
  }
  joinThreads();
  for (auto& s : streams_) {
    s->stop();
  }
  writeClockPairs();
  writeStats(true);
  const int status = writer_.waitForFileClosed();
  return status == 0 ? ML2REC_OK : ML2REC_ERR_IO;
}

void Session::writeClockPairs() {
  // Bracket the other clock between two MONOTONIC reads and pair it with their midpoint.
  auto pair = [](TimeSyncStream* stream, int64_t (*read)()) {
    const int64_t a = monotonicNs();
    const int64_t other = read();
    const int64_t b = monotonicNs();
    stream->write(a + (b - a) / 2, other);
  };
  pair(boottime_, &boottimeNs);
  pair(realtime_, &realtimeNs);
}

void Session::writeStats(bool cleanStop) {
  stats_->write(monotonicNs(), streams_, writer_.getBackgroundThreadQueueByteSize(), cleanStop);
}

// After a failed write VRS throws every later record away, so no stream is being recorded any more.
void Session::checkFile() {
  if (!fileFailed_ && writer_.getFileError() != 0) {
    fileFailed_ = true;
    for (auto& s : streams_) {
      s->fail();
    }
  }
}

void Session::housekeeping() {
  nameThread("ml2rec-house");
  std::unique_lock<std::mutex> lock(wakeMutex_);
  while (running_) {
    wake_.wait_for(lock, std::chrono::seconds(1), [this] { return !running_.load(); });
    if (!running_) {
      break;
    }
    writeClockPairs();
    for (auto& s : streams_) {
      s->updateHealth(monotonicNs());
    }
    checkFile();
    writeStats(false);
  }
}

int Session::writeFrame(const ml2rec_frame_input& in) {
  if (state_ != State::kRunning) {
    return ML2REC_ERR_STATE;
  }
  const int64_t start = monotonicNs();
  if (start >= nextUnityPairNs_) {
    nextUnityPairNs_ = start + 1000000000LL;
    unityTime_->write(start, static_cast<int64_t>(std::llround(in.unity_realtime_s * 1e9)));
  }
  const float nativeMs = static_cast<float>(monotonicNs() - start) * 1e-6f;
  unity_->write(in, start, 0, 0, nativeMs);
  return fileFailed_ ? ML2REC_ERR_IO : ML2REC_OK;
}

int Session::streamLabel(int32_t stream, char* out, uint32_t capacity) const {
  if (stream < 0 || stream >= streamCount() || streams_[stream]->label().size() >= capacity) {
    return ML2REC_ERR_INVALID_ARG;
  }
  std::strcpy(out, streams_[stream]->label().c_str());
  return ML2REC_OK;
}

int Session::stats(int32_t stream, ml2rec_stream_stats* out) {
  if (stream < 0 || stream >= static_cast<int32_t>(streams_.size())) {
    return ML2REC_ERR_INVALID_ARG;
  }
  streams_[stream]->counters().fill(out);
  return ML2REC_OK;
}

}  // namespace ml2rec
