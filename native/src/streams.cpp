#include "streams.h"

#include <sys/resource.h>

#include <chrono>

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

EyeGazeStream::EyeGazeStream() : StreamBase(RecordableTypeId::GazeRecordableClass, "magicleap2/eye_gaze", "eye_gaze") {
  setTag("device_frame", "openxr_view");
  setTag("timestamp_meaning", "eye tracker sample time (gaze pose time), CLOCK_MONOTONIC");
  setTag("units_unverified", "pupil_diameter_meter, openness, eye_in_skull_position");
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

const Record* EyeGazeStream::createConfigurationRecord() {
  config_.streamId.set(1);
  config_.algorithmName.stage("magicleap2_xr_ml_eye_tracker");
  config_.algorithmVersion.stage("XR_ML_eye_tracker v1");
  config_.nominalRateHz.set(60.0);
  config_.userCalibrated.set(false);
  config_.userCalibrationError.set(layout::kNaNf);
  return createRecord(configTimeS_, Record::Type::CONFIGURATION, layout::EyeGazeConfig::kVersion,
                      vrs::DataSource(config_));
}

void EyeGazeStream::write(const XrEyeSample& s) {
  counters_.framesIn++;
  const int64_t tNs = s.gaze.tNs != 0 ? s.gaze.tNs : s.queryTNs;
  if (tNs == 0) {
    counters_.framesDropped++;
    return;
  }
  data_.trackerTimestampNs.set(tNs);
  data_.systemTimestampNs.set(monotonicNs());
  const XrPoseSample* eyes[2] = {&s.left, &s.right};
  layout::SingleEyeGaze* aria[2] = {&data_.leftEye, &data_.rightEye};
  layout::SingleEyeMl2* ml2[2] = {&data_.leftEyeMl2, &data_.rightEyeMl2};
  for (int i = 0; i < 2; ++i) {
    aria[i]->gazeOriginValid.set(eyes[i]->valid);
    aria[i]->gazeOriginInDeviceMeterXyz.set(p3(eyes[i]->position));
    aria[i]->gazeDirectionValid.set(eyes[i]->valid);
    aria[i]->gazeDirectionInDeviceNormalizedXyz.set(p3(forward(eyes[i]->orientation)));
    aria[i]->entrancePupilPositionValid.set(false);
    aria[i]->entrancePupilPositionInDeviceMeterXyz.set(vrs::Point3Df(0, 0, 0));
    aria[i]->pupilDiameterValid.set(s.pupilValid[i]);
    aria[i]->pupilDiameterMeter.set(s.pupilDiameter[i]);
    aria[i]->blinkValid.set(false);
    aria[i]->blink.set(false);
    aria[i]->validScore.set(layout::kNaNf);
    ml2[i]->confidence.set(eyes[i]->confidence);
    ml2[i]->poseTimestampNs.set(eyes[i]->tNs);
    ml2[i]->poseInDeviceQxyzw.set(q4(eyes[i]->orientation));
    ml2[i]->geometricValid.set(s.geometricValid[i]);
    ml2[i]->geometricTimestampNs.set(s.geometricTNs[i]);
    ml2[i]->openness.set(s.openness[i]);
    ml2[i]->eyeInSkullPosition.set(vrs::Point2Df(s.eyeInSkull[i][0], s.eyeInSkull[i][1]));
    ml2[i]->pupilTimestampNs.set(s.pupilTNs[i]);
  }
  data_.gazeOriginCombinedInDeviceValid.set(s.gaze.valid);
  data_.gazeOriginCombinedInDeviceMeterXyz.set(p3(s.gaze.position));
  data_.gazeDirectionCombinedInDeviceValid.set(s.gaze.valid);
  data_.gazeDirectionCombinedInDeviceNormalizedXyz.set(p3(forward(s.gaze.orientation)));
  // ML2 reports a fixation point, not a vergence distance; the distance is derived offline.
  data_.convergenceDistanceValid.set(false);
  data_.convergenceDistanceMeter.set(layout::kNaNf);
  data_.interocularDistanceValid.set(false);
  data_.interocularDistanceMeter.set(layout::kNaNf);
  data_.foveatedGazeEnabled.set(false);
  data_.foveatedGazeTrackingStateType.set(0);
  data_.foveatedGazeDirectionCombinedInDeviceNormalizedXyz.set(vrs::Point3Df(0, 0, 0));
  data_.spatialGazePointValid.set(s.fixation.valid);
  data_.spatialGazePointInDeviceMeterXyz.set(p3(s.fixation.position));
  data_.gazeConfidence.set(s.gaze.confidence);
  data_.gazePoseInDeviceQxyzw.set(q4(s.gaze.orientation));
  data_.fixationConfidence.set(s.fixation.confidence);
  data_.posesQueryTimestampNs.set(s.queryTNs);
  data_.posesQueryXrTimeNs.set(s.queryXrTime);
  data_.trackerXrTimeNs.set(s.gaze.xrTime);
  data_.gazeAtSampleTimeValid.set(s.atSampleTimeValid);
  data_.gazeOriginAtSampleTimeInDeviceMeterXyz.set(p3(s.atSampleTimeOrigin));
  data_.gazeDirectionAtSampleTimeInDeviceNormalizedXyz.set(p3(s.atSampleTimeDirection));
  data_.gazeInWorldValid.set(s.worldValid);
  data_.gazeOriginInWorldMeterXyz.set(p3(s.worldOrigin));
  data_.gazeDirectionInWorldNormalizedXyz.set(p3(s.worldDirection));
  data_.posesResult.set(s.posesResult);
  data_.geometricResult.set(s.geometricResult);
  data_.pupilResult.set(s.pupilResult);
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
  if (s.xrTime == lastXrTime_ || s.tNs == 0) {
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
  setTag("pose", "T_world_device: OpenXR VIEW space located in the app space, right-handed");
  setTag("timestamp_meaning", "the time the pose was located at (predicted display time)");
  addRecordFormat(Record::Type::DATA, layout::HeadPose::kVersion, data_.getContentBlock(), {&data_});
}

const Record* HeadPoseStream::createConfigurationRecord() {
  return createRecord(configTimeS_, Record::Type::CONFIGURATION, 0);
}

void HeadPoseStream::write(const XrHeadSample& s) {
  counters_.framesIn++;
  if (s.tNs == 0) {
    counters_.framesDropped++;
    return;
  }
  data_.captureTimestampNs.set(s.tNs);
  data_.xrTimeNs.set(s.xrTime);
  data_.locationFlags.set(s.locationFlags);
  data_.velocityFlags.set(s.velocityFlags);
  data_.txyzOdometryDevice.set(p3(s.position));
  data_.qxyzwOdometryDevice.set(q4(s.orientation));
  data_.deviceLinearVelocityOdometry.set(p3(s.linearVelocity));
  data_.angularVelocityDevice.set(p3(s.angularVelocity));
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
  setTag("pair_meaning", "monotonic_timestamp_ns = CLOCK_MONOTONIC, real_timestamp_ns = domain");
  addRecordFormat(Record::Type::CONFIGURATION, layout::TimeSyncConfig::kVersion,
                  config_.getContentBlock(), {&config_});
  addRecordFormat(Record::Type::DATA, layout::TimeSyncData::kVersion, data_.getContentBlock(),
                  {&data_});
}

const Record* TimeSyncStream::createConfigurationRecord() {
  config_.streamId.set(getRecordableInstanceId());
  config_.sampleRateHz.set(rateHz_);
  config_.mode.stage(domain_);
  return createRecord(configTimeS_, Record::Type::CONFIGURATION, layout::TimeSyncConfig::kVersion,
                      vrs::DataSource(config_));
}

void TimeSyncStream::write(int64_t mono, int64_t domainNs) {
  counters_.framesIn++;
  data_.monotonicTimestampNs.set(mono);
  data_.realTimestampNs.set(domainNs);
  data_.broadcasterId.set(0);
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
                        uint64_t queueBytes) {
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
