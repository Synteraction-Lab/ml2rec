#include "session.h"

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "clock.h"
#include "thread_name.h"

namespace ml2rec {

namespace {

// Records stay in memory this long before the writer thread takes them, so late frames (the
// encoder's delay) still land in time order.
constexpr double kWriteDelayS = 2.0;

// The eye tracker keeps only its latest sample, and when that sample becomes available jitters
// by several milliseconds. Polling at the tracker's own rate (once per Unity frame) reads some
// samples twice and misses the next, so a core thread polls well above the fastest tracker rate.
constexpr auto kEyePollPeriod = std::chrono::milliseconds(2);
// While the tracker gives no sample time (not ready, or an error), write its state at about this
// rate so the stream still shows it.
constexpr int64_t kEyeFallbackPeriodNs = 16666667;

bool wantsCamera2Twins(const ml2rec_video_config& c) {
  return c.source == ML2REC_SOURCE_CAMERA2 && c.twin_every_n > 0;
}

bool isCamera2MixedReality(const ml2rec_video_config& c) {
  return c.source == ML2REC_SOURCE_CAMERA2 && c.kind == ML2REC_VIDEO_RGB_MR;
}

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

int Session::enableXrStreams(uint32_t flags) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (state_ != State::kConfiguring) {
    return ML2REC_ERR_STATE;
  }
  xrFlags_ = flags;
  return ML2REC_OK;
}

int32_t Session::addStream(std::unique_ptr<StreamBase> stream) {
  streams_.push_back(std::move(stream));
  videos_.push_back(nullptr);
  return static_cast<int32_t>(streams_.size() - 1);
}

int Session::addVideo(const ml2rec_video_config& config, int32_t* outStream) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (state_ != State::kConfiguring) {
    return ML2REC_ERR_STATE;
  }
  if ((config.kind != ML2REC_VIDEO_RGB_CV && config.kind != ML2REC_VIDEO_RGB_MR) ||
      config.width == 0 || config.height == 0 || !(config.fps > 0) ||
      config.bitrate_bps > INT32_MAX || config.codec != ML2REC_CODEC_H265) {
    return ML2REC_ERR_INVALID_ARG;
  }
  // Camera2 twins come from a second camera that the mixed reality camera evicts, and the mixed
  // reality camera itself has no second one.
  bool twins = wantsCamera2Twins(config), mixedReality = isCamera2MixedReality(config);
  for (const VideoStream* v : videos_) {
    if (v != nullptr) {
      twins |= wantsCamera2Twins(v->config());
      mixedReality |= isCamera2MixedReality(v->config());
    }
  }
  if (twins && mixedReality) {
    return ML2REC_ERR_INVALID_ARG;
  }
  auto stream = std::make_unique<VideoStream>(
      config, [this] { return writer_.getBackgroundThreadQueueByteSize(); });
  VideoStream* video = stream.get();
  *outStream = addStream(std::move(stream));
  videos_[*outStream] = video;
  return ML2REC_OK;
}

int Session::addDummy(const ml2rec_dummy_config& config, int32_t* outStream) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (state_ != State::kConfiguring) {
    return ML2REC_ERR_STATE;
  }
  if (!(config.rate_hz > 0) || config.bytes_per_record == 0) {
    return ML2REC_ERR_INVALID_ARG;
  }
  *outStream = addStream(std::make_unique<DummyStream>(config.rate_hz, config.bytes_per_record));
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
  if (xrFlags_ & ML2REC_XR_EYE_GAZE) {
    auto s = std::make_unique<EyeGazeStream>();
    eye_ = s.get();
    addStream(std::move(s));
  }
  if (xrFlags_ & ML2REC_XR_GAZE_BEHAVIOR) {
    auto s = std::make_unique<GazeBehaviorStream>();
    gazeBehavior_ = s.get();
    addStream(std::move(s));
  }
  if (xrFlags_ & ML2REC_XR_HEAD_POSE) {
    auto s = std::make_unique<HeadPoseStream>();
    head_ = s.get();
    addStream(std::move(s));
  }
  {
    auto s = std::make_unique<UnityFrameStream>();
    unity_ = s.get();
    addStream(std::move(s));
  }
  uint16_t timeInstance = 1;
  auto addTime = [&](const char* domain, double rate) {
    auto s = std::make_unique<TimeSyncStream>(timeInstance++, domain, rate);
    TimeSyncStream* raw = s.get();
    addStream(std::move(s));
    return raw;
  };
  boottime_ = addTime("BOOTTIME", 1.0);
  realtime_ = addTime("REALTIME", 1.0);
  unityTime_ = addTime("UNITY_REALTIME", 1.0);
  if (xrFlags_ & ML2REC_XR_TIME_PAIRS) {
    xrTime_ = addTime("XR_TIME", 1.0);
  }
  {
    auto s = std::make_unique<StatsStream>();
    stats_ = s.get();
    addStream(std::move(s));
  }
  std::vector<std::string> labels;
  for (auto& s : streams_) {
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

  // Streams start before the file exists, so what they learn on start (an encoder's name) is in
  // their configuration records. Records made meanwhile wait in memory for the writer.
  int result = ML2REC_OK;
  for (auto& s : streams_) {
    const int st = s->start();
    if (st != ML2REC_OK && result == ML2REC_OK) {
      result = st;  // the session keeps running; the stream reports its failure in its stats
    }
  }
  // Creating the file writes the configuration records, so the eye size limits are read first. If
  // the tracker is not ready yet, pollEye() adds them later.
  if (eye_ != nullptr) {
    float w = 0, h = 0;
    if (XrReader::get().staticData(&w, &h)) {
      eye_->setStaticData(w, h);
      eyeStaticDataWritten_ = true;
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
  if (eye_ != nullptr || gazeBehavior_ != nullptr) {
    eyePoll_ = std::thread([this] { pollEye(); });
  }
  return result;
}

void Session::joinThreads() {
  running_ = false;
  wake_.notify_all();
  if (housekeeping_.joinable()) {
    housekeeping_.join();
  }
  if (eyePoll_.joinable()) {
    eyePoll_.join();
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
  // Stopping the cameras takes about a second, and the pairs are due once a second.
  writeClockPairs();
  for (auto& s : streams_) {
    s->stop();
  }
  writeClockPairs();
  stats_->write(monotonicNs(), [this] {
    std::vector<const StreamCounters*> c;
    for (auto& s : streams_) c.push_back(&s->counters());
    return c;
  }(), writer_.getBackgroundThreadQueueByteSize(), true);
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
  std::vector<const StreamCounters*> counters;
  for (auto& s : streams_) {
    counters.push_back(&s->counters());
  }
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
    stats_->write(monotonicNs(), counters, writer_.getBackgroundThreadQueueByteSize(), false);
  }
}

void Session::pollEye() {
  nameThread("ml2rec-eye");
  XrReader& xr = XrReader::get();
  int64_t lastGazeXrTime = 0;
  int64_t lastFallbackNs = 0;
  while (running_) {
    const int64_t now = monotonicNs();
    const int64_t xrNow = xr.monotonicNsToXrTime(now);
    if (xrNow > 0 && eye_ != nullptr) {
      const int64_t gazeXrTime = xr.latestGazeXrTime(xrNow);
      const bool fresh = gazeXrTime != 0
                             ? std::llabs(gazeXrTime - lastGazeXrTime) >= kSameSampleNs
                             : now - lastFallbackNs >= kEyeFallbackPeriodNs;
      if (fresh) {
        XrEyeSample eye;
        if (xr.readEye(xrNow, &eye)) {
          if (!eyeStaticDataWritten_) {
            float w = 0, h = 0;
            if (xr.staticData(&w, &h)) {
              eye_->updateStaticData(w, h);
              eyeStaticDataWritten_ = true;
            }
          }
          eye_->write(eye);
        }
        lastGazeXrTime = gazeXrTime;
        lastFallbackNs = now;
      }
    }
    if (xrNow > 0 && gazeBehavior_ != nullptr) {
      XrGazeBehaviorSample behavior;
      if (xr.readGazeBehavior(&behavior)) {
        gazeBehavior_->write(behavior);
      }
    }
    std::this_thread::sleep_for(kEyePollPeriod);
  }
}

int Session::writeFrame(const ml2rec_frame_input& in) {
  if (state_ != State::kRunning) {
    return ML2REC_ERR_STATE;
  }
  const int64_t start = monotonicNs();
  XrReader& xr = XrReader::get();
  const int64_t displayXr = xr.predictedDisplayXrTime();
  const int64_t displayTNs = displayXr > 0 ? xr.xrTimeToMonotonicNs(displayXr) : 0;

  // The eye streams are read by pollEye(); the head pose is read here, at the time Unity renders.
  if (head_ != nullptr) {
    XrHeadSample head;
    if (xr.readHead(displayXr, &head)) {
      head_->write(head);
    }
  }
  if (start >= nextXrPairNs_) {
    nextXrPairNs_ = start + 1000000000LL;
    unityTime_->write(start, static_cast<int64_t>(std::llround(in.unity_realtime_s * 1e9)));
    if (xrTime_ != nullptr) {
      const int64_t xrNow = xr.monotonicNsToXrTime(start);
      if (xrNow > 0) {
        xrTime_->write(start, xrNow);
      }
    }
  }
  const float nativeMs = static_cast<float>(monotonicNs() - start) * 1e-6f;
  unity_->write(in, start, displayXr, displayTNs, nativeMs);
  return fileFailed_ ? ML2REC_ERR_IO : ML2REC_OK;
}

int Session::submitFrame(int32_t stream, const ml2rec_image_frame& frame) {
  if (state_ != State::kRunning) {
    return ML2REC_ERR_STATE;
  }
  if (stream < 0 || stream >= static_cast<int32_t>(videos_.size()) || videos_[stream] == nullptr) {
    return ML2REC_ERR_INVALID_ARG;
  }
  return videos_[stream]->submitFrame(frame);
}

int Session::writeEncoded(int32_t stream, const ml2rec_encoded_frame& frame) {
  if (state_ != State::kRunning) {
    return ML2REC_ERR_STATE;
  }
  if (stream < 0 || stream >= static_cast<int32_t>(videos_.size()) || videos_[stream] == nullptr) {
    return ML2REC_ERR_INVALID_ARG;
  }
  VideoStream* v = videos_[stream];
  v->counters().framesIn++;
  FrameMeta meta;
  meta.captureTNs = frame.capture_t_ns;
  meta.rawTimeNs = frame.raw_capture_time_ns;
  meta.arrivalTNs = monotonicNs();
  meta.frameNumber = frame.frame_number;
  return v->writeEncoded(frame.data, frame.size, frame.is_keyframe != 0, frame.capture_t_ns / 1000,
                         meta);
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
