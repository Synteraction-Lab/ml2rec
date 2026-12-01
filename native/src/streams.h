// The low-rate streams: eye gaze, gaze behaviour, head pose, time pairs, Unity frames and stats.
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "layouts.h"
#include "recordable.h"
#include "sampler.h"
#include "xr_reader.h"

namespace ml2rec {

class EyeGazeStream : public StreamBase, public Sampled {
 public:
  EyeGazeStream();
  void join(StreamHost& host) override { host.sampler.add(this); }
  int64_t sample(const SampleTime& now) override;

 protected:
  const vrs::Record* createConfigurationRecord() override;

 private:
  void write(const XrEyeSample& sample, const SampleTime& now);
  // Writes another configuration record, which replaces the first, once the tracker gives its limits.
  void writeStaticData(const SampleTime& now);

  layout::EyeGazeConfig config_;
  layout::EyeGaze data_;
  bool staticDataWritten_ = false;
  int64_t lastXrTime_ = 0;
};

class GazeBehaviorStream : public StreamBase, public Sampled {
 public:
  GazeBehaviorStream();
  void join(StreamHost& host) override { host.sampler.add(this); }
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
  void join(StreamHost& host) override { host.sampler.add(this); }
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
  void join(StreamHost& host) override { host.sampler.add(this); }
  int start() override;
  void stopSource() override;
  void drain() override;
  int64_t sample(const SampleTime& now) override;

 private:
  int64_t lastXrTime_ = 0;
  layout::RenderedPose data_;
};

// Pairs of (t_ns on MONOTONIC, the same instant in another clock domain), once a second.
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

// A clock of the system's.
class SystemTimeStream : public TimeSyncStream, public Ticked {
 public:
  SystemTimeStream(std::string domain, int64_t (*read)());
  void join(StreamHost& host) override { host.ticked.push_back(this); }
  void tick(When when) override;

 private:
  int64_t (*const read_)();
};

class XrTimeStream : public TimeSyncStream, public Ticked {
 public:
  XrTimeStream() : TimeSyncStream("XR_TIME") {}
  void join(StreamHost& host) override { host.ticked.push_back(this); }
  void tick(When when) override;
};

class UnityTimeStream : public TimeSyncStream, public FrameDriven {
 public:
  UnityTimeStream() : TimeSyncStream("UNITY_REALTIME") {}
  void join(StreamHost& host) override { host.frameDriven.push_back(this); }
  void onFrame(const UnityFrame& frame) override;

 private:
  int64_t nextNs_ = 0;
};

class UnityFrameStream : public StreamBase, public FrameDriven {
 public:
  UnityFrameStream();
  void join(StreamHost& host) override { host.frameDriven.push_back(this); }
  void onFrame(const UnityFrame& frame) override;

 private:
  layout::UnityFrame data_;
};

// The counters of every stream of the session.
class StatsStream : public StreamBase, public Ticked {
 public:
  StatsStream();
  void join(StreamHost& host) override;
  void tick(When when) override;

 protected:
  // One small record a second, and it says what the others dropped.
  bool mayWrite() const override { return true; }
  const vrs::Record* createConfigurationRecord() override;

 private:
  const std::vector<std::unique_ptr<StreamBase>>* streams_ = nullptr;
  std::function<uint64_t()> writerQueueBytes_;
  layout::StatsConfig config_;
  layout::Stats data_;
};

}  // namespace ml2rec
