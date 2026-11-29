// The low-rate streams: eye gaze, gaze behaviour, head pose, time pairs, Unity frames, stats and
// the synthetic dummy stream.
#pragma once

#include <atomic>
#include <thread>
#include <vector>

#include "layouts.h"
#include "recordable.h"
#include "xr_reader.h"

namespace ml2rec {

// The runtime reports one tracker sample's time a few microseconds differently on each call, so
// times closer than this are the same sample.
constexpr int64_t kSameSampleNs = 1000000;

class EyeGazeStream : public StreamBase {
 public:
  EyeGazeStream();
  // Before the file is created: goes into the first configuration record.
  void setStaticData(float eyeWidthMax, float eyeHeightMax);
  // While recording: writes another configuration record, which replaces the first.
  void updateStaticData(float eyeWidthMax, float eyeHeightMax);
  void write(const XrEyeSample& sample);

 protected:
  const vrs::Record* createConfigurationRecord() override;

 private:
  layout::EyeGazeConfig config_;
  layout::EyeGaze data_;
  int64_t lastXrTime_ = 0;
};

class GazeBehaviorStream : public StreamBase {
 public:
  GazeBehaviorStream();
  void write(const XrGazeBehaviorSample& sample);

 protected:
  const vrs::Record* createConfigurationRecord() override;

 private:
  layout::GazeBehavior data_;
  int64_t lastXrTime_ = 0;
};

class HeadPoseStream : public StreamBase {
 public:
  HeadPoseStream();
  void write(const XrHeadSample& sample);

 protected:
  const vrs::Record* createConfigurationRecord() override;

 private:
  layout::HeadPose data_;
};

// One stream per clock domain: pairs of (t_ns on MONOTONIC, the same instant in the domain).
class TimeSyncStream : public StreamBase {
 public:
  TimeSyncStream(uint16_t instance, std::string domain, double rateHz);
  void write(int64_t monotonicNs, int64_t domainNs);

 protected:
  const vrs::Record* createConfigurationRecord() override;

 private:
  std::string domain_;
  double rateHz_;
  layout::TimeSyncConfig config_;
  layout::TimeSyncData data_;
};

class UnityFrameStream : public StreamBase {
 public:
  UnityFrameStream();
  void write(const ml2rec_frame_input& input, int64_t tNs, int64_t displayXrTime,
             int64_t displayTNs, float nativeWriteMs);

 protected:
  const vrs::Record* createConfigurationRecord() override;

 private:
  layout::UnityFrame data_;
};

class StatsStream : public StreamBase {
 public:
  StatsStream();
  void setLabels(std::vector<std::string> labels) { labels_ = std::move(labels); }
  void write(int64_t tNs, const std::vector<const StreamCounters*>& counters, uint64_t queueBytes,
             bool cleanStop);

 protected:
  const vrs::Record* createConfigurationRecord() override;

 private:
  std::vector<std::string> labels_;
  layout::StatsConfig config_;
  layout::Stats data_;
};

// Fixed-size records at a fixed rate, on its own thread: a write-throughput test.
class DummyStream : public StreamBase {
 public:
  DummyStream(float rateHz, uint32_t bytesPerRecord);
  ~DummyStream() override;
  int start() override;
  void stop() override;

 protected:
  const vrs::Record* createConfigurationRecord() override;

 private:
  void run();

  float rateHz_;
  std::vector<uint8_t> payload_;
  layout::DummyData data_;
  std::atomic<bool> running_{false};
  std::thread thread_;
};

}  // namespace ml2rec
