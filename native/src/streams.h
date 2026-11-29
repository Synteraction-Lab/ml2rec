// The housekeeping streams: time pairs, Unity frames and stats.
#pragma once

#include <memory>
#include <vector>

#include "layouts.h"
#include "recordable.h"

namespace ml2rec {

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
  const vrs::Record* createConfigurationRecord() override;

 private:
  std::vector<std::string> labels_;
  layout::StatsConfig config_;
  layout::Stats data_;
};

}  // namespace ml2rec
