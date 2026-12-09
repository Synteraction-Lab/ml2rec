// The IMU streams against the fake sensors.
#include "imu.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "fake_sensors.h"
#include "no_alloc.h"
#include "xr_recording.h"

namespace {

const std::vector<std::string> kLabels = {"imu_left_accelerometer", "imu_left_gyroscope",
                                          "imu_right_accelerometer", "imu_right_gyroscope"};
const std::vector<std::string> kNames = {
    "Headset Left Accelerometer Sensor", "Headset Left Gyroscope Sensor",
    "Headset Right Accelerometer Sensor", "Headset Right Gyroscope Sensor"};
const std::string kLeftGyroscope = kNames[1];

struct Samples : vrs::RecordFormatStreamPlayer {
  std::vector<double> recordTimes;
  std::vector<int64_t> arrivals;  // per sample
  std::vector<int64_t> times, mlTimes;
  std::vector<vrs::Point3Df> values;
  size_t largestBatch = 0;
  std::string sensorName, sensorVendor;
  double nominalRateHz = 0;
  int32_t type = 0, minDelayUs = 0;
  float resolution = 0;

  bool onDataLayoutRead(const vrs::CurrentRecord& r, size_t, vrs::DataLayout& dl) override {
    if (r.recordType == vrs::Record::Type::CONFIGURATION) {
      sensorName = dl.findDataPieceString("sensor_name")->get();
      sensorVendor = dl.findDataPieceString("sensor_vendor")->get();
      nominalRateHz = dl.findDataPieceValue<double>("nominal_rate_hz")->get();
      type = dl.findDataPieceValue<int32_t>("android_sensor_type")->get();
      minDelayUs = dl.findDataPieceValue<int32_t>("min_delay_us")->get();
      resolution = dl.findDataPieceValue<float>("resolution")->get();
      return true;
    }
    recordTimes.push_back(r.timestamp);
    const int64_t arrival = dl.findDataPieceValue<int64_t>("arrival_timestamp_ns")->get();
    std::vector<int64_t> t, ml;
    std::vector<vrs::Point3Df> v;
    dl.findDataPieceVector<int64_t>("capture_timestamp_ns")->get(t);
    dl.findDataPieceVector<int64_t>("capture_mltime_ns")->get(ml);
    EXPECT_EQ(ml.size(), t.size());
    EXPECT_DOUBLE_EQ(r.timestamp, static_cast<double>(*std::max_element(t.begin(), t.end())) * 1e-9);
    auto* accelerations = dl.findDataPieceVector<vrs::Point3Df>("acceleration_m_per_s2");
    auto* velocities = dl.findDataPieceVector<vrs::Point3Df>("angular_velocity_rad_per_s");
    EXPECT_NE(accelerations == nullptr, velocities == nullptr);
    EXPECT_EQ(type, accelerations != nullptr ? 1 : 4);
    (accelerations != nullptr ? accelerations : velocities)->get(v);
    EXPECT_EQ(t.size(), v.size());
    largestBatch = std::max(largestBatch, t.size());
    times.insert(times.end(), t.begin(), t.end());
    mlTimes.insert(mlTimes.end(), ml.begin(), ml.end());
    values.insert(values.end(), v.begin(), v.end());
    arrivals.insert(arrivals.end(), t.size(), arrival);
    return true;
  }
};

class Imu : public XrRecording {
 protected:
  void start(const fake_sensors::Options& options = {}, int expected = ML2REC_OK) {
    sensors_.reset();
    sensors_ = std::make_unique<fake_sensors::Install>(options);
    create(test_config::Config().imu());
    EXPECT_EQ(ml2rec_session_start(s_, path_.c_str()), expected) << ml2rec_last_error();
    clock_.waitForSleepers(1);
  }
  // Once the sensor thread waits too.
  void startAll(const fake_sensors::Options& options = {}, int expected = ML2REC_OK) {
    start(options, expected);
    clock_.waitForSleepers(2);
  }
  void TearDown() override {
    XrRecording::TearDown();
    EXPECT_EQ(fake_sensors::violations(), 0);
    EXPECT_EQ(fake_sensors::running(), 0);
  }

  std::unique_ptr<fake_sensors::Install> sensors_;
};

TEST_F(Imu, RecordsEverySampleOfEverySensor) {
  fake_sensors::Options o;
  o.clockDriftPpm = 15;
  startAll(o);
  const int64_t t0 = ml2rec_clock_monotonic_ns();
  clock_.advanceMs(10000);
  stop();
  for (size_t i = 0; i < kLabels.size(); ++i) {
    const Samples s = read<Samples>(kLabels[i]);
    EXPECT_EQ(s.nominalRateHz, 1024);
    EXPECT_EQ(s.sensorName, kNames[i]);
    EXPECT_EQ(s.sensorVendor, "Invensense");
    EXPECT_EQ(s.minDelayUs, 1000);
    EXPECT_EQ(s.resolution, 0.5f);
    ASSERT_NEAR(static_cast<double>(s.times.size()), 10240, 30);
    EXPECT_EQ(s.largestBatch, 24u);
    EXPECT_TRUE(std::is_sorted(s.recordTimes.begin(), s.recordTimes.end()));
    for (size_t k = 0; k < s.times.size(); ++k) {
      EXPECT_EQ(s.values[k].x(), fake_sensors::queueMark(i, k));  // of its own sensor
      EXPECT_EQ(s.values[k].y(), fake_sensors::indexMark(k));     // none lost, none twice
      EXPECT_EQ(s.values[k].z(), fake_sensors::gravity(s.type, k));
      // When the fake sensor took it, whatever its clock says. The conversion is as old as the batch.
      EXPECT_NEAR(static_cast<double>(s.times[k] - t0), (k + 1) * 1e9 / 1024, 500);
      EXPECT_EQ(s.mlTimes[k], fake_sensors::sensorTimeNs(t0 + std::llround((k + 1) * 1e9 / 1024)));
      const int64_t age = s.arrivals[k] - s.times[k];
      EXPECT_GE(age, 1999000);
      EXPECT_LE(age, 2001000 + 24 * 976563);
    }
  }
}

// As seen on the headset.
TEST_F(Imu, AnOldSampleGivenAgainKeepsItsOldTime) {
  fake_sensors::Options o;
  o.repeats = kLeftGyroscope;
  startAll(o);
  clock_.advanceMs(1000);
  stop();
  const Samples s = read<Samples>("imu_left_gyroscope");
  ASSERT_GT(s.times.size(), 600u);
  EXPECT_EQ(s.times[551], s.times[300]);
  EXPECT_EQ(s.values[551].y(), fake_sensors::indexMark(300));
  EXPECT_NEAR(s.times[552] - s.times[550], 2 * 976562, 5);
  EXPECT_TRUE(std::is_sorted(s.recordTimes.begin(), s.recordTimes.end()));
}

TEST_F(Imu, WithoutTheClockSamplesAreDroppedAndCounted) {
  fake_sensors::Options o;
  o.clockUnavailable = true;
  startAll(o);
  clock_.advanceMs(1000);
  const ml2rec_stream_stats st = stats(kLabels[0]);
  EXPECT_GT(st.frames_in, 900u);
  EXPECT_EQ(st.frames_dropped, st.frames_in);
  EXPECT_EQ(st.state, ML2REC_STREAM_WAITING);
  stop();
  EXPECT_TRUE(read<Samples>(kLabels[0]).times.empty());
}

TEST_F(Imu, CountsSamplesNotBatches) {
  startAll();
  clock_.advanceMs(5000);
  const ml2rec_stream_stats st = stats(kLabels[1]);
  EXPECT_NEAR(static_cast<double>(st.frames_in), 5 * 1024, 30);
  EXPECT_EQ(st.frames_in, st.frames_written);
  EXPECT_EQ(st.frames_dropped, 0u);
  EXPECT_GE(st.bytes_written, st.frames_written * 20);
  stop();
  EXPECT_EQ(read<Samples>(kLabels[1]).times.size(), st.frames_written);
}

TEST_F(Imu, StartsTheHeadsetsSensorsAndNoOthers) {
  startAll();
  clock_.advanceMs(1000);
  EXPECT_EQ(fake_sensors::started(), kNames);
  EXPECT_EQ(fake_sensors::running(), 4);
}

TEST_F(Imu, IsOffUnlessEnabled) {
  const fake_sensors::Install sensors;
  XrRecording::start(test_config::kHeadPose);
  clock_.advanceMs(1000);
  EXPECT_TRUE(fake_sensors::started().empty());
  for (int32_t i = 0; i < ml2rec_session_stream_count(s_); ++i) {
    char label[64];
    ml2rec_session_stream_label(s_, i, label, sizeof(label));
    EXPECT_EQ(std::string(label).rfind("imu_", 0), std::string::npos) << label;
  }
}

TEST_F(Imu, ASensorThatCannotBeUsedFailsAlone) {
  const struct {
    std::string fake_sensors::Options::*what;
    int start;
  } cases[] = {{&fake_sensors::Options::missing, ML2REC_ERR_UNSUPPORTED},
               {&fake_sensors::Options::sameNameType, ML2REC_ERR_UNSUPPORTED},
               {&fake_sensors::Options::cannotStart, ML2REC_OK}};
  for (const auto& c : cases) {
    fake_sensors::Options o;
    o.*c.what = kLeftGyroscope;
    startAll(o, c.start);
    clock_.advanceMs(4000);
    EXPECT_EQ(stats("imu_left_gyroscope").state, ML2REC_STREAM_FAILED);
    for (const char* label : {"imu_left_accelerometer", "imu_right_gyroscope"}) {
      EXPECT_EQ(stats(label).state, ML2REC_STREAM_RUNNING);
    }
    EXPECT_EQ(fake_sensors::running(), 3);
    stop();
  }
}

// The thread must not spin on a queue that nobody can read.
TEST_F(Imu, AQueueThatBreaksFailsAlone) {
  fake_sensors::Options o;
  o.breaks = kLeftGyroscope;
  startAll(o);
  clock_.advanceMs(4000);
  EXPECT_EQ(stats("imu_left_gyroscope").state, ML2REC_STREAM_FAILED);
  EXPECT_EQ(stats("imu_right_gyroscope").state, ML2REC_STREAM_RUNNING);
  EXPECT_EQ(fake_sensors::running(), 3);
  EXPECT_LT(fake_sensors::waits(), 4 * 4 * 45);
}

TEST_F(Imu, AThreadThatCannotWaitFailsItsStreams) {
  fake_sensors::Options o;
  o.waitBreaks = true;
  start(o);
  while (stats(kLabels[0]).state != ML2REC_STREAM_FAILED) {
    std::this_thread::yield();
  }
  stop();
  for (const std::string& label : kLabels) {
    EXPECT_TRUE(read<Samples>(label).times.empty());
  }
}

TEST_F(Imu, ASilentSensorIsLateAndOneThatStopsIsLost) {
  const int64_t t0 = ml2rec_clock_monotonic_ns();
  fake_sensors::Options o;
  o.gives = [t0](const std::string& name, int64_t tNs) {
    const int64_t s = (tNs - t0) / 1000000000;
    if (name == kLeftGyroscope) return s >= 5;
    if (name == "Headset Right Gyroscope Sensor") return s < 2 || s >= 8;
    return true;
  };
  startAll(o);
  EXPECT_EQ(stats("imu_left_gyroscope").state, ML2REC_STREAM_WAITING);
  clock_.advanceMs(1500);
  EXPECT_EQ(stats("imu_right_gyroscope").state, ML2REC_STREAM_RUNNING);
  clock_.advanceMs(4000 - 1500 + 900);
  EXPECT_EQ(stats("imu_left_gyroscope").state, ML2REC_STREAM_LATE);  // nothing 2 s after the start
  EXPECT_EQ(stats("imu_left_accelerometer").state, ML2REC_STREAM_RUNNING);
  clock_.advanceMs(2000);
  EXPECT_EQ(stats("imu_left_gyroscope").state, ML2REC_STREAM_RUNNING);
  EXPECT_EQ(stats("imu_right_gyroscope").state, ML2REC_STREAM_LOST);
  clock_.advanceMs(2000);
  EXPECT_EQ(stats("imu_right_gyroscope").state, ML2REC_STREAM_RUNNING);
}

TEST_F(Imu, AStopReadsWhatHasArrived) {
  fake_sensors::Options o;
  o.wakeDelayNs = 1000000000;  // so the thread wakes 5 times a second
  startAll(o);
  clock_.advanceMs(1100);
  const int64_t stopped = ml2rec_clock_monotonic_ns();
  stop();
  EXPECT_EQ(fake_sensors::running(), 0);
  for (const std::string& label : kLabels) {
    const Samples s = read<Samples>(label);
    ASSERT_FALSE(s.times.empty());
    EXPECT_LE(stopped - s.times.back(), 2001000 + 24 * 976563);
  }
}

TEST_F(Imu, AStopDoesNotWaitForSamples) {
  fake_sensors::Options o;
  o.gives = [](const std::string&, int64_t) { return false; };
  startAll(o);
  clock_.advanceMs(1000);
  const int64_t before = ml2rec_clock_monotonic_ns();
  stop();  // time stands still meanwhile
  EXPECT_EQ(ml2rec_clock_monotonic_ns(), before);
}

// A record must not sort ahead of the configuration.
TEST_F(Imu, LeavesOutABatchFromBeforeTheSession) {
  const fake_sensors::Install sensors;
  ml2rec::WriterBacklog backlog({}, 0, [] { return 0; });
  ml2rec::ImuStream stream(ml2rec::ImuStream::allowed()[0]);
  stream.setBacklog(&backlog);
  ASSERT_EQ(stream.start(), ML2REC_OK);
  const int64_t now = ml2rec_clock_monotonic_ns();
  stream.setConfigTime(now);
  std::vector<ml2rec::SensorSample> batch(4);
  for (int64_t i = 0; i < 4; ++i) {
    batch[i].sensorTimeNs = fake_sensors::sensorTimeNs(now - 4000000 + i * 1000000);
  }
  stream.write(batch.data(), batch.size(), now);
  EXPECT_EQ(stream.counters().framesIn, 0u);
  batch[3].sensorTimeNs += 1000000;
  stream.write(batch.data(), batch.size(), now);
  EXPECT_EQ(stream.counters().framesWritten, 4u);
}

TEST_F(Imu, DropsWholeBatchesAndCountsTheirSamples) {
  const fake_sensors::Install sensors;
  uint64_t queueBytes = 100;
  ml2rec::WriterBacklog backlog({10, 10}, 0, [&] { return queueBytes; });
  backlog.update();
  ml2rec::ImuStream stream(ml2rec::ImuStream::allowed()[0]);
  stream.setBacklog(&backlog);
  ASSERT_EQ(stream.start(), ML2REC_OK);
  std::vector<ml2rec::SensorSample> batch(24);
  for (auto& s : batch) s.sensorTimeNs = fake_sensors::sensorTimeNs(ml2rec_clock_monotonic_ns());
  stream.write(batch.data(), batch.size(), 1);
  EXPECT_EQ(stream.counters().framesIn, 24u);
  EXPECT_EQ(stream.counters().framesDropped, 24u);
  EXPECT_EQ(stream.counters().framesWritten, 0u);
  EXPECT_EQ(stream.counters().state, ML2REC_STREAM_WAITING);
}

TEST_F(Imu, CountsUpstreamRawTimestampAnomaliesSeparately) {
  const fake_sensors::Install sensors;
  ml2rec::WriterBacklog backlog({}, 0, [] { return 0; });
  ml2rec::ImuStream stream(ml2rec::ImuStream::allowed()[0]);
  stream.setBacklog(&backlog);
  ASSERT_EQ(stream.start(), ML2REC_OK);
  const int64_t now = ml2rec_clock_monotonic_ns();
  stream.setConfigTime(now);
  const int64_t base = fake_sensors::sensorTimeNs(now + 1000000);
  // 0: base, 1: +976 us (normal), 2: +976 us (repeat), 3: base (reversal), 4: +6 ms (gap)
  const int64_t rawTimes[] = {base, base + 976562, base + 976562, base, base + 6976562};
  std::vector<ml2rec::SensorSample> batch(5);
  for (size_t i = 0; i < 5; ++i) batch[i].sensorTimeNs = rawTimes[i];
  stream.write(batch.data(), batch.size(), now + 10000000);
  const ml2rec::ImuAnomalyCounts a = stream.anomalyCounts();
  EXPECT_EQ(a.rawGaps, 1u);
  EXPECT_EQ(a.rawRepeats, 1u);
  EXPECT_EQ(a.rawReversals, 1u);
  EXPECT_EQ(stream.counters().gaps.load(), 1u);
  EXPECT_EQ(stream.counters().framesWritten.load(), 5u);
}

TEST_F(Imu, StagingBatchAllocatesNothingInSteadyState) {
  const fake_sensors::Install sensors;
  uint64_t queueBytes = 100;
  ml2rec::WriterBacklog backlog({10, 10}, 0, [&] { return queueBytes; });
  backlog.update();
  ml2rec::ImuStream stream(ml2rec::ImuStream::allowed()[0]);
  stream.setBacklog(&backlog);
  ASSERT_EQ(stream.start(), ML2REC_OK);
  const int64_t now = ml2rec_clock_monotonic_ns();
  stream.setConfigTime(now);
  std::vector<ml2rec::SensorSample> batch(24);
  for (size_t i = 0; i < batch.size(); ++i) {
    batch[i].sensorTimeNs = fake_sensors::sensorTimeNs(now + static_cast<int64_t>(i + 1) * 1000000);
  }
  // Warm up the staging vectors once; full backlog stops right before VRS RecordManager insertion.
  stream.write(batch.data(), batch.size(), now + 30000000);
  for (size_t i = 0; i < batch.size(); ++i) {
    batch[i].sensorTimeNs += 30000000;
  }
  ml2rec::test::ScopedNoAlloc guard;
  stream.write(batch.data(), batch.size(), now + 60000000);
  EXPECT_EQ(guard.allocations(), 0u);
}

}  // namespace
