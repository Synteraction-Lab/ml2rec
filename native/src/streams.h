// The low-rate streams: eye gaze, gaze behaviour, head pose, time pairs, Unity frames and stats.
#pragma once

#include <memory>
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

 private:
  layout::GazeBehavior data_;
  int64_t lastXrTime_ = 0;
};

class HeadPoseStream : public StreamBase {
 public:
  HeadPoseStream();
  void write(const XrHeadSample& sample);

 private:
  layout::HeadPose data_;
};

// One stream per clock domain, once a second: pairs of (t_ns on MONOTONIC, the same instant in the domain).
class TimeSyncStream : public StreamBase {
 public:
  explicit TimeSyncStream(std::string domain);
  void write(int64_t monotonicNs, int64_t domainNs);

 protected:
  const vrs::Record* createConfigurationRecord() override;

 private:
  std::string domain_;
  layout::TimeSyncConfig config_;
  layout::TimeSyncData data_;
  int64_t lastMonotonicNs_ = 0;
};

class UnityFrameStream : public StreamBase {
 public:
  UnityFrameStream();
  void write(const ml2rec_frame_input& input, int64_t tNs, int64_t displayXrTime,
             int64_t displayTNs, float nativeWriteMs);

 private:
  layout::UnityFrame data_;
};

class StatsStream : public StreamBase {
 public:
  StatsStream();
  void setLabels(std::vector<std::string> labels) { labels_ = std::move(labels); }
  void write(int64_t tNs, const std::vector<std::unique_ptr<StreamBase>>& streams,
             uint64_t queueBytes, bool cleanStop);

 protected:
  // One small record a second, and it says what the others dropped.
  bool mayWrite() const override { return true; }
  const vrs::Record* createConfigurationRecord() override;

 private:
  std::vector<std::string> labels_;
  layout::StatsConfig config_;
  layout::Stats data_;
};

}  // namespace ml2rec
