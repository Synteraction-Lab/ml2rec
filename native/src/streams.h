// The low-rate streams: eye gaze, gaze behaviour, head pose, time pairs, Unity frames and stats.
#pragma once

#include <memory>
#include <optional>
#include <vector>

#include "gaze_predictor.h"
#include "layouts.h"
#include "recordable.h"
#include "sampler.h"
#include "xr_reader.h"

namespace ml2rec {

class EyeGazeStream : public StreamBase, public Sampled {
 public:
  // With prediction it sleeps until the next sample is due, instead of polling all the time.
  explicit EyeGazeStream(bool predict);
  int64_t sample(const SampleTime& now) override;

 protected:
  const vrs::Record* createConfigurationRecord() override;

 private:
  void write(const XrEyeSample& sample);
  // Writes another configuration record, which replaces the first, once the tracker gives its limits.
  void writeStaticData(const SampleTime& now);

  layout::EyeGazeConfig config_;
  layout::EyeGaze data_;
  const bool predict_;
  GazePredictor predictor_;
  bool staticDataWritten_ = false;
  int64_t lastXrTime_ = 0;
};

class GazeBehaviorStream : public StreamBase, public Sampled {
 public:
  GazeBehaviorStream();
  int64_t sample(const SampleTime& now) override;

 private:
  void write(const XrGazeBehaviorSample& sample);

  layout::GazeBehavior data_;
  int64_t lastXrTime_ = 0;
};

// The head pose at evenly spaced times in the near past.
class HeadPoseStream : public StreamBase, public Sampled {
 public:
  explicit HeadPoseStream(double rateHz);
  int start() override;
  void stopSource() override;
  int64_t sample(const SampleTime& now) override;

 protected:
  const vrs::Record* createConfigurationRecord() override;

 private:
  // The first pose is the one of this moment.
  void startGrid(const SampleTime& now);
  // Reads the poses up to a time, or some of them: then it returns true.
  bool readUntil(const SampleTime& now, int64_t lastTNs);
  int64_t timeOf(int64_t index) const;
  void write(const XrHeadSample& sample, int64_t tNs, int64_t queryTNs);

  const double rateHz_;
  uint64_t generation_ = 0;
  int64_t firstTNs_ = 0;  // of the grid
  int64_t next_ = 0;      // index of the next pose
  layout::HeadPoseConfig config_;
  layout::HeadPose data_;
};

// The poses the app rendered with, as it submitted them.
class RenderedPoseStream : public StreamBase, public Sampled {
 public:
  RenderedPoseStream();
  int start() override;
  void stopSource() override;
  void drain() override;
  int64_t sample(const SampleTime& now) override;

 private:
  void writeWaiting();

  std::optional<int64_t> xrMinusTNs_;  // none until the sampler has called
  int64_t lastXrTime_ = 0;
  layout::RenderedPose data_;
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
             int64_t displayTNs, float lastWriteFrameMs);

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
