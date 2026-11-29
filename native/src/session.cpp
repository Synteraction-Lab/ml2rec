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

VideoStream* Session::video(int32_t stream) {
  return stream >= 0 && stream < streamCount() ? dynamic_cast<VideoStream*>(streams_[stream].get())
                                               : nullptr;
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
  for (int32_t i = 0; i < streamCount(); ++i) {
    if (const VideoStream* v = video(i)) {
      twins |= wantsCamera2Twins(v->config());
      mixedReality |= isCamera2MixedReality(v->config());
    }
  }
  if (twins && mixedReality) {
    return ML2REC_ERR_INVALID_ARG;
  }
  add<VideoStream>(config, [this] { return writer_.getBackgroundThreadQueueByteSize(); });
  *outStream = lastIndex();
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
  add<DummyStream>(config.rate_hz, config.bytes_per_record);
  *outStream = lastIndex();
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
  if (xrFlags_ & ML2REC_XR_EYE_GAZE) eye_ = add<EyeGazeStream>();
  if (xrFlags_ & ML2REC_XR_GAZE_BEHAVIOR) gazeBehavior_ = add<GazeBehaviorStream>();
  if (xrFlags_ & ML2REC_XR_HEAD_POSE) head_ = add<HeadPoseStream>();
  unity_ = add<UnityFrameStream>();
  boottime_ = add<TimeSyncStream>("BOOTTIME");
  realtime_ = add<TimeSyncStream>("REALTIME");
  unityTime_ = add<TimeSyncStream>("UNITY_REALTIME");
  if (xrFlags_ & ML2REC_XR_TIME_PAIRS) xrTime_ = add<TimeSyncStream>("XR_TIME");
  stats_ = add<StatsStream>();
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
  if (xrTime_ != nullptr) {
    const int64_t now = monotonicNs();
    const int64_t xrNow = XrReader::get().monotonicNsToXrTime(now);
    if (xrNow > 0) {
      xrTime_->write(now, xrNow);
    }
  }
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
  if (start >= nextUnityPairNs_) {
    nextUnityPairNs_ = start + 1000000000LL;
    unityTime_->write(start, static_cast<int64_t>(std::llround(in.unity_realtime_s * 1e9)));
  }
  const float nativeMs = static_cast<float>(monotonicNs() - start) * 1e-6f;
  unity_->write(in, start, displayXr, displayTNs, nativeMs);
  return fileFailed_ ? ML2REC_ERR_IO : ML2REC_OK;
}

int Session::submitFrame(int32_t stream, const ml2rec_image_frame& frame) {
  if (state_ != State::kRunning) {
    return ML2REC_ERR_STATE;
  }
  VideoStream* v = video(stream);
  return v != nullptr ? v->submitFrame(frame) : ML2REC_ERR_INVALID_ARG;
}

int Session::writeEncoded(int32_t stream, const ml2rec_encoded_frame& frame) {
  if (state_ != State::kRunning) {
    return ML2REC_ERR_STATE;
  }
  VideoStream* v = video(stream);
  if (v == nullptr) {
    return ML2REC_ERR_INVALID_ARG;
  }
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
