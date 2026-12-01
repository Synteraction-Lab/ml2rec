// A recording session: one VRS file, its streams, the housekeeping thread, the sampler and the sensor thread.
#pragma once

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <vrs/RecordFileWriter.h>
#include <vrs/WriteFileHandler.h>

#include "call_gate.h"
#include "imu.h"
#include "sampler.h"
#include "stop_event.h"
#include "streams.h"
#include "video_stream.h"

namespace ml2rec {

// Another session of this process is recording, or its file is not closed yet.
struct AlreadyRecording : std::runtime_error {
  AlreadyRecording() : std::runtime_error("another recording is running or still stopping") {}
};

class Session {
 public:
  // `file`: what the recording is written through; null for VRS's own.
  explicit Session(BacklogLimits limits = {}, std::unique_ptr<vrs::WriteFileHandler> file = nullptr);
  ~Session();

  int setTag(const std::string& key, const std::string& value);
  int enableXrStreams(uint32_t flags);
  int setHeadPoseRate(double rateHz);
  int enableImu();
  int addVideo(const ml2rec_video_config& config, int32_t* outStream);
  // Throws AlreadyRecording, and may then be called again later.
  int start(const std::string& path);
  int stop();

  int writeFrame(const ml2rec_frame_input& input);
  int submitFrame(int32_t stream, const ml2rec_image_frame& frame);
  int writeEncoded(int32_t stream, const ml2rec_encoded_frame& frame);
  int32_t streamCount() const { return static_cast<int32_t>(streams_.size()); }
  int streamLabel(int32_t stream, char* out, uint32_t capacity) const;
  int stats(int32_t stream, ml2rec_stream_stats* out);

 private:
  enum class State { kConfiguring, kRunning, kStopped };
  // At the end of a scope: unless the session is running, another one may start.
  struct EndRecording {
    const std::atomic<State>& state;
    ~EndRecording();
  };

  template <typename Stream, typename... Args>
  Stream* add(Args&&... args) {
    auto stream = std::make_unique<Stream>(std::forward<Args>(args)...);
    Stream* raw = stream.get();
    streams_.push_back(std::move(stream));
    return raw;
  }
  int32_t lastIndex() const { return streamCount() - 1; }
  VideoStream* video(int32_t stream);  // null if it is not a video stream
  int startStreams(const std::string& path);
  void stopStreams();
  void finishStreams();
  void checkFile();
  void housekeeping();
  void writeClockPairs();
  void writeStats(bool cleanStop);

  std::mutex mutex_;
  std::atomic<State> state_{State::kConfiguring};  // written under mutex_, read by any thread
  CallGate gate_;  // open while running: frames from the app
  std::map<std::string, std::string> tags_;
  uint32_t xrFlags_ = 0;
  double headPoseRateHz_ = 60;
  bool imu_ = false;
  WriterBacklog backlog_;
  std::vector<std::unique_ptr<StreamBase>> streams_;

  UnityFrameStream* unity_ = nullptr;
  TimeSyncStream* boottime_ = nullptr;
  TimeSyncStream* realtime_ = nullptr;
  TimeSyncStream* xrTime_ = nullptr;
  TimeSyncStream* unityTime_ = nullptr;
  StatsStream* stats_ = nullptr;
  int64_t nextUnityPairNs_ = 0;
  float lastWriteFrameMs_ = layout::kNaNf;

  vrs::RecordFileWriter writer_;
  std::atomic<bool> fileFailed_{false};  // a write failed: nothing more reaches the file
  std::thread housekeeping_;
  Sampler sampler_;
  SensorThread sensors_;
  StopEvent stopHousekeeping_;
};

}  // namespace ml2rec
