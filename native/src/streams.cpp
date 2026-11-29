#include "streams.h"

#include <sys/resource.h>

#include <chrono>
#include <cstdlib>

#include "clock.h"

namespace ml2rec {

using vrs::Record;
using vrs::RecordableTypeId;

namespace {

vrs::Point3Df p3(const Vec3f& v) { return vrs::Point3Df(v.x, v.y, v.z); }
vrs::Point4Df q4(const Quatf& q) { return vrs::Point4Df(q.x, q.y, q.z, q.w); }

// OpenXR looks down -Z.
Vec3f forward(const Quatf& q) {
  const float x = q.x, y = q.y, z = q.z, w = q.w;
  return {-(2 * (x * z + w * y)), -(2 * (y * z - w * x)), -(1 - 2 * (x * x + y * y))};
}

}  // namespace

// ---- Eye gaze ---------------------------------------------------------------------------------

EyeGazeStream::EyeGazeStream()
    : StreamBase(RecordableTypeId::GazeRecordableClass, "magicleap2/eye_gaze", "eye_gaze") {
  setTag("head_frame", "OpenXR VIEW space, right-handed, metres");
  setTag("world_frame", "OpenXR app space, right-handed, metres");
  setTag("timestamp_meaning", "eye tracker sample time (gaze pose time), CLOCK_MONOTONIC");
  setTag("units_unverified", "pupil_diameter, openness, eye_in_skull_xy");
  addRecordFormat(Record::Type::CONFIGURATION, layout::EyeGazeConfig::kVersion,
                  config_.getContentBlock(), {&config_});
  addRecordFormat(Record::Type::DATA, layout::EyeGaze::kVersion, data_.getContentBlock(), {&data_});
  config_.eyeWidthMax.set(layout::kNaNf);
  config_.eyeHeightMax.set(layout::kNaNf);
}

void EyeGazeStream::setStaticData(float eyeWidthMax, float eyeHeightMax) {
  config_.eyeWidthMax.set(eyeWidthMax);
  config_.eyeHeightMax.set(eyeHeightMax);
}

void EyeGazeStream::updateStaticData(float eyeWidthMax, float eyeHeightMax) {
  setStaticData(eyeWidthMax, eyeHeightMax);
  createRecord(nsToSeconds(monotonicNs()), Record::Type::CONFIGURATION,
               layout::EyeGazeConfig::kVersion, vrs::DataSource(config_));
}

const Record* EyeGazeStream::createConfigurationRecord() {
  config_.source.stage("XR_ML_eye_tracker");
  config_.nominalRateHz.set(60.0);
  return createRecord(configTimeS_, Record::Type::CONFIGURATION, layout::EyeGazeConfig::kVersion,
                      vrs::DataSource(config_));
}

void EyeGazeStream::write(const XrEyeSample& s) {
  // Polling is faster than the tracker, so most reads return the sample already written.
  if (s.gaze.xrTime != 0 && lastXrTime_ != 0 && std::llabs(s.gaze.xrTime - lastXrTime_) < kSameSampleNs) {
    return;
  }
  const int64_t tNs = s.gaze.tNs != 0 ? s.gaze.tNs : s.queryTNs;
  if (tNs != 0 && beforeStart(tNs)) {
    return;
  }
  counters_.framesIn++;
  if (tNs == 0) {
    counters_.framesDropped++;
    return;
  }
  if (s.gaze.xrTime != 0) {
    lastXrTime_ = s.gaze.xrTime;
  }
  data_.trackerTimestampNs.set(tNs);
  data_.trackerXrTimeNs.set(s.gaze.xrTime);
  data_.queryTimestampNs.set(s.queryTNs);
  data_.queryXrTimeNs.set(s.queryXrTime);
  data_.writeTimestampNs.set(monotonicNs());
  data_.gazeValid.set(s.gaze.valid);
  data_.gazeConfidence.set(s.gaze.confidence);
  data_.gazeOriginInHeadM.set(p3(s.gaze.position));
  data_.gazeDirectionInHead.set(p3(forward(s.gaze.orientation)));
  data_.gazeQxyzwInHead.set(q4(s.gaze.orientation));
  const XrPoseSample* eyes[2] = {&s.left, &s.right};
  layout::EyeSide* sides[2] = {&data_.left, &data_.right};
  for (int i = 0; i < 2; ++i) {
    layout::EyeSide& e = *sides[i];
    e.poseValid.set(eyes[i]->valid);
    e.confidence.set(eyes[i]->confidence);
    e.poseTimestampNs.set(eyes[i]->tNs);
    e.originInHeadM.set(p3(eyes[i]->position));
    e.directionInHead.set(p3(forward(eyes[i]->orientation)));
    e.qxyzwInHead.set(q4(eyes[i]->orientation));
    e.geometricValid.set(s.geometricValid[i]);
    e.geometricTimestampNs.set(s.geometricTNs[i]);
    e.openness.set(s.openness[i]);
    e.eyeInSkullXy.set(vrs::Point2Df(s.eyeInSkull[i][0], s.eyeInSkull[i][1]));
    e.pupilValid.set(s.pupilValid[i]);
    e.pupilTimestampNs.set(s.pupilTNs[i]);
    e.pupilDiameter.set(s.pupilDiameter[i]);
  }
  data_.fixationValid.set(s.fixation.valid);
  data_.fixationConfidence.set(s.fixation.confidence);
  data_.fixationPointInHeadM.set(p3(s.fixation.position));
  data_.gazeAtSampleTimeValid.set(s.atSampleTimeValid);
  data_.gazeOriginAtSampleTimeInHeadM.set(p3(s.atSampleTimeOrigin));
  data_.gazeDirectionAtSampleTimeInHead.set(p3(s.atSampleTimeDirection));
  data_.gazeInWorldValid.set(s.worldValid);
  data_.gazeOriginInWorldM.set(p3(s.worldOrigin));
  data_.gazeDirectionInWorld.set(p3(s.worldDirection));
  data_.posesXrResult.set(s.posesResult);
  data_.geometricXrResult.set(s.geometricResult);
  data_.pupilXrResult.set(s.pupilResult);
  createRecord(nsToSeconds(tNs), Record::Type::DATA, layout::EyeGaze::kVersion,
               vrs::DataSource(data_));
  counters_.framesWritten++;
  counters_.bytesWritten += data_.getFixedData().size();
  counters_.lastTNs = tNs;
}

// ---- Gaze behaviour ---------------------------------------------------------------------------

GazeBehaviorStream::GazeBehaviorStream()
    : StreamBase(RecordableTypeId::GazeRecordableClass, "magicleap2/gaze_behavior",
                 "gaze_behavior") {
  setTag("units_unverified", "amplitude, direction, velocity");
  addRecordFormat(Record::Type::DATA, layout::GazeBehavior::kVersion, data_.getContentBlock(),
                  {&data_});
}

const Record* GazeBehaviorStream::createConfigurationRecord() {
  return createRecord(configTimeS_, Record::Type::CONFIGURATION, 0);
}

void GazeBehaviorStream::write(const XrGazeBehaviorSample& s) {
  // The runtime repeats the last behaviour until a new one arrives; keep one record per sample.
  if (s.tNs == 0 || std::llabs(s.xrTime - lastXrTime_) < kSameSampleNs || beforeStart(s.tNs)) {
    return;
  }
  lastXrTime_ = s.xrTime;
  counters_.framesIn++;
  data_.captureTimestampNs.set(s.tNs);
  data_.xrTimeNs.set(s.xrTime);
  data_.valid.set(s.valid);
  data_.behaviorType.set(static_cast<uint8_t>(s.type));
  data_.onsetTimestampNs.set(s.onsetTNs);
  data_.durationS.set(static_cast<double>(s.durationNs) * 1e-9);
  data_.metaValid.set(s.metaValid);
  data_.amplitude.set(s.amplitude);
  data_.direction.set(s.direction);
  data_.velocity.set(s.velocity);
  data_.xrResult.set(s.result);
  createRecord(nsToSeconds(s.tNs), Record::Type::DATA, layout::GazeBehavior::kVersion,
               vrs::DataSource(data_));
  counters_.framesWritten++;
  counters_.lastTNs = s.tNs;
}

// ---- Head pose --------------------------------------------------------------------------------

HeadPoseStream::HeadPoseStream()
    : StreamBase(RecordableTypeId::PoseRecordableClass, "magicleap2/head", "head_pose") {
  setTag("pose", "T_world_head: OpenXR VIEW space located in the app space, right-handed, metres");
  setTag("timestamp_meaning", "the time the pose was located at (predicted display time)");
  addRecordFormat(Record::Type::DATA, layout::HeadPose::kVersion, data_.getContentBlock(), {&data_});
}

const Record* HeadPoseStream::createConfigurationRecord() {
  return createRecord(configTimeS_, Record::Type::CONFIGURATION, 0);
}

void HeadPoseStream::write(const XrHeadSample& s) {
  if (s.tNs != 0 && beforeStart(s.tNs)) {
    return;
  }
  counters_.framesIn++;
  if (s.tNs == 0) {
    counters_.framesDropped++;
    return;
  }
  data_.captureTimestampNs.set(s.tNs);
  data_.xrTimeNs.set(s.xrTime);
  data_.locationFlags.set(s.locationFlags);
  data_.velocityFlags.set(s.velocityFlags);
  data_.tWorldHeadTxyz.set(p3(s.position));
  data_.tWorldHeadQxyzw.set(q4(s.orientation));
  data_.linearVelocityInWorld.set(p3(s.linearVelocity));
  data_.angularVelocityInWorld.set(p3(s.angularVelocity));
  data_.xrResult.set(s.result);
  createRecord(nsToSeconds(s.tNs), Record::Type::DATA, layout::HeadPose::kVersion,
               vrs::DataSource(data_));
  counters_.framesWritten++;
  counters_.lastTNs = s.tNs;
}

// ---- Time pairs -------------------------------------------------------------------------------

TimeSyncStream::TimeSyncStream(uint16_t instance, std::string domain, double rateHz)
    : StreamBase(RecordableTypeId::TimeRecordableClass, "magicleap2/time", "time_" + domain),
      domain_(std::move(domain)),
      rateHz_(rateHz) {
  setTag("time_domain", domain_);
  addRecordFormat(Record::Type::CONFIGURATION, layout::TimeSyncConfig::kVersion,
                  config_.getContentBlock(), {&config_});
  addRecordFormat(Record::Type::DATA, layout::TimeSyncData::kVersion, data_.getContentBlock(),
                  {&data_});
}

const Record* TimeSyncStream::createConfigurationRecord() {
  config_.domain.stage(domain_);
  config_.sampleRateHz.set(rateHz_);
  return createRecord(configTimeS_, Record::Type::CONFIGURATION, layout::TimeSyncConfig::kVersion,
                      vrs::DataSource(config_));
}

void TimeSyncStream::write(int64_t mono, int64_t domainNs) {
  counters_.framesIn++;
  data_.monotonicTimestampNs.set(mono);
  data_.domainTimestampNs.set(domainNs);
  createRecord(nsToSeconds(mono), Record::Type::DATA, layout::TimeSyncData::kVersion,
               vrs::DataSource(data_));
  counters_.framesWritten++;
  counters_.lastTNs = mono;
}

// ---- Unity frames -----------------------------------------------------------------------------

UnityFrameStream::UnityFrameStream()
    : StreamBase(RecordableTypeId::EventRecordableClass, "ml2rec/unity_frame", "unity_frame") {
  addRecordFormat(Record::Type::DATA, layout::UnityFrame::kVersion, data_.getContentBlock(),
                  {&data_});
}

const Record* UnityFrameStream::createConfigurationRecord() {
  return createRecord(configTimeS_, Record::Type::CONFIGURATION, 0);
}

void UnityFrameStream::write(const ml2rec_frame_input& in, int64_t tNs, int64_t displayXrTime,
                             int64_t displayTNs, float nativeWriteMs) {
  counters_.framesIn++;
  data_.captureTimestampNs.set(tNs);
  data_.frameCount.set(in.unity_frame_count);
  data_.unityRealtimeS.set(in.unity_realtime_s);
  data_.deltaTimeS.set(in.unity_delta_time_s);
  data_.predictedDisplayTimestampNs.set(displayTNs);
  data_.predictedDisplayXrTimeNs.set(displayXrTime);
  data_.cpuMainThreadMs.set(in.cpu_main_thread_ms);
  data_.cpuRenderThreadMs.set(in.cpu_render_thread_ms);
  data_.gpuFrameMs.set(in.gpu_frame_ms);
  data_.mainThreadCaptureMs.set(in.main_thread_capture_ms);
  data_.nativeWriteFrameMs.set(nativeWriteMs);
  data_.gcAllocatedBytes.set(in.gc_allocated_bytes);
  createRecord(nsToSeconds(tNs), Record::Type::DATA, layout::UnityFrame::kVersion,
               vrs::DataSource(data_));
  counters_.framesWritten++;
  counters_.lastTNs = tNs;
}

// ---- Stats ------------------------------------------------------------------------------------

StatsStream::StatsStream()
    : StreamBase(RecordableTypeId::EventRecordableClass, "ml2rec/stats", "stats") {
  addRecordFormat(Record::Type::CONFIGURATION, layout::StatsConfig::kVersion,
                  config_.getContentBlock(), {&config_});
  addRecordFormat(Record::Type::DATA, layout::Stats::kVersion, data_.getContentBlock(), {&data_});
}

const Record* StatsStream::createConfigurationRecord() {
  config_.streamLabels.stage(labels_);
  return createRecord(configTimeS_, Record::Type::CONFIGURATION, layout::StatsConfig::kVersion,
                      vrs::DataSource(config_));
}

void StatsStream::write(int64_t tNs, const std::vector<const StreamCounters*>& counters,
                        uint64_t queueBytes, bool cleanStop) {
  std::vector<uint64_t> in, written, dropped, bytes;
  for (const StreamCounters* c : counters) {
    in.push_back(c->framesIn.load());
    written.push_back(c->framesWritten.load());
    dropped.push_back(c->framesDropped.load());
    bytes.push_back(c->bytesWritten.load());
  }
  rusage usage{};
  getrusage(RUSAGE_SELF, &usage);
  data_.captureTimestampNs.set(tNs);
  data_.framesIn.stage(in);
  data_.framesWritten.stage(written);
  data_.framesDropped.stage(dropped);
  data_.bytesWritten.stage(bytes);
  data_.writerQueueBytes.set(queueBytes);
  data_.processUserCpuS.set(usage.ru_utime.tv_sec + usage.ru_utime.tv_usec * 1e-6);
  data_.processSystemCpuS.set(usage.ru_stime.tv_sec + usage.ru_stime.tv_usec * 1e-6);
  data_.processMaxRssKb.set(usage.ru_maxrss);
  data_.cleanStop.set(cleanStop);
  createRecord(nsToSeconds(tNs), Record::Type::DATA, layout::Stats::kVersion,
               vrs::DataSource(data_));
  counters_.framesWritten++;
  counters_.lastTNs = tNs;
}

// ---- Dummy ------------------------------------------------------------------------------------

DummyStream::DummyStream(float rateHz, uint32_t bytesPerRecord)
    : StreamBase(RecordableTypeId::UnitTest1, "ml2rec/dummy", "dummy"),
      rateHz_(rateHz),
      payload_(bytesPerRecord) {
  // Pseudo-random bytes, so compression does not flatter the throughput numbers.
  uint32_t state = 0x12345678u;
  for (auto& b : payload_) {
    state = state * 1664525u + 1013904223u;
    b = static_cast<uint8_t>(state >> 24);
  }
  addRecordFormat(Record::Type::DATA, layout::DummyData::kVersion,
                  data_.getContentBlock() + vrs::ContentBlock(vrs::ContentType::CUSTOM),
                  {&data_});
}

DummyStream::~DummyStream() { stop(); }

const Record* DummyStream::createConfigurationRecord() {
  return createRecord(configTimeS_, Record::Type::CONFIGURATION, 0);
}

int DummyStream::start() {
  StreamBase::start();
  running_ = true;
  thread_ = std::thread([this] { run(); });
  return ML2REC_OK;
}

void DummyStream::stop() {
  running_ = false;
  if (thread_.joinable()) {
    thread_.join();
  }
  StreamBase::stop();
}

void DummyStream::run() {
  const auto period = std::chrono::nanoseconds(static_cast<int64_t>(1e9 / rateHz_));
  auto next = std::chrono::steady_clock::now();
  uint64_t sequence = 0;
  while (running_) {
    const int64_t tNs = monotonicNs();
    counters_.framesIn++;
    data_.captureTimestampNs.set(tNs);
    data_.sequence.set(sequence++);
    createRecord(nsToSeconds(tNs), Record::Type::DATA, layout::DummyData::kVersion,
                 vrs::DataSource(data_, vrs::DataSourceChunk(payload_.data(), payload_.size())));
    counters_.framesWritten++;
    counters_.bytesWritten += payload_.size();
    counters_.lastTNs = tNs;
    next += period;
    std::this_thread::sleep_until(next);
  }
}

}  // namespace ml2rec
