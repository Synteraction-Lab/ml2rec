// A recording session: one VRS file, its streams and the housekeeping thread.
#pragma once

#include <atomic>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <vrs/RecordFileWriter.h>

#include "streams.h"

namespace ml2rec {

class Session {
 public:
  Session();
  ~Session();

  int setTag(const std::string& key, const std::string& value);
  int start(const std::string& path);
  int stop();

  int writeFrame(const ml2rec_frame_input& input);
  int32_t streamCount() const { return static_cast<int32_t>(streams_.size()); }
  int streamLabel(int32_t stream, char* out, uint32_t capacity) const;
  int stats(int32_t stream, ml2rec_stream_stats* out);

 private:
  enum class State { kConfiguring, kRunning, kStopped };

  template <typename Stream, typename... Args>
  Stream* add(Args&&... args) {
    auto stream = std::make_unique<Stream>(std::forward<Args>(args)...);
    Stream* raw = stream.get();
    streams_.push_back(std::move(stream));
    return raw;
  }
  int startStreams(const std::string& path);
  void joinThreads();
  void checkFile();
  void housekeeping();
  void writeClockPairs();
  void writeStats(bool cleanStop);

  std::mutex mutex_;
  std::mutex stopMutex_;  // held by stop() until the file is closed
  std::atomic<State> state_{State::kConfiguring};  // written under mutex_, read by any thread
  std::map<std::string, std::string> tags_;
  std::vector<std::unique_ptr<StreamBase>> streams_;

  UnityFrameStream* unity_ = nullptr;
  TimeSyncStream* boottime_ = nullptr;
  TimeSyncStream* realtime_ = nullptr;
  TimeSyncStream* unityTime_ = nullptr;
  StatsStream* stats_ = nullptr;
  int64_t nextUnityPairNs_ = 0;

  vrs::RecordFileWriter writer_;
  std::atomic<bool> running_{false};
  std::atomic<bool> fileFailed_{false};  // a write failed: nothing more reaches the file
  std::thread housekeeping_;
  std::mutex wakeMutex_;
  std::condition_variable wake_;
};

}  // namespace ml2rec
