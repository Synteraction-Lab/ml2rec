// The head pose stream against the fake runtime.
#include <gtest/gtest.h>

#include <cmath>
#include <vector>

#include <vrs/DataLayout.h>

#include "streams.h"
#include "writer_backlog.h"
#include "xr_recording.h"

namespace {

struct Poses : vrs::RecordFormatStreamPlayer {
  std::vector<int64_t> times, queries, xrTimes;
  std::vector<vrs::Point4Df> orientations;
  double nominalRateHz = 0;
  bool onDataLayoutRead(const vrs::CurrentRecord& r, size_t, vrs::DataLayout& dl) override {
    if (r.recordType == vrs::Record::Type::CONFIGURATION) {
      nominalRateHz = dl.findDataPieceValue<double>("nominal_rate_hz")->get();
    } else {
      times.push_back(dl.findDataPieceValue<int64_t>("capture_timestamp_ns")->get());
      queries.push_back(dl.findDataPieceValue<int64_t>("query_timestamp_ns")->get());
      xrTimes.push_back(dl.findDataPieceValue<int64_t>("xr_time_ns")->get());
      orientations.push_back(dl.findDataPieceValue<vrs::Point4Df>("T_world_head_qxyzw")->get());
    }
    return true;
  }
};

class HeadPose : public XrRecording {
 protected:
  void start(double rateHz) { XrRecording::start(ML2REC_XR_HEAD_POSE, rateHz); }
  ml2rec_stream_stats stats() { return XrRecording::stats("head_pose"); }
  Poses stopAndRead() {
    stop();
    return read<Poses>("head_pose");
  }
};

TEST_F(HeadPose, IsEvenlySpacedAndInThePast) {
  for (double rateHz : {0.0, 1.0, 2.0, 5.0, 30.0, 200.0, 1000.0}) {
    start(rateHz);
    clock_.advanceMs(10000);
    EXPECT_EQ(stats().frames_dropped, 0u) << rateHz;
    const int64_t stopped = ml2rec_clock_monotonic_ns();
    const Poses p = stopAndRead();
    const double rate = rateHz != 0 ? rateHz : 60;
    EXPECT_EQ(p.nominalRateHz, rate);
    ASSERT_NEAR(static_cast<double>(p.times.size()), 10 * rate, 1 + 0.003 * rate);
    for (size_t i = 0; i < p.times.size(); ++i) {
      if (i > 0) EXPECT_NEAR(p.times[i] - p.times[i - 1], 1e9 / rate, 1);
      if (p.queries[i] < stopped) EXPECT_GE(p.queries[i] - p.times[i], 100000000);
      EXPECT_LE(p.queries[i] - p.times[i], 112000000) << rate;
      EXPECT_EQ(p.xrTimes[i] - p.times[i], fake_xr::gXrOffsetNs);
      // The pose of the time asked for.
      const float yaw = fake_xr::headYaw(p.xrTimes[i]);
      EXPECT_NEAR(p.orientations[i].y(), std::sin(yaw / 2), 1e-4);
    }
  }
}

TEST_F(HeadPose, CoversTheRecordingFromStartToStop) {
  const int64_t started = ml2rec_clock_monotonic_ns();
  start(60);
  clock_.advanceMs(1000);
  const int64_t stopped = ml2rec_clock_monotonic_ns();
  const Poses p = stopAndRead();
  ASSERT_FALSE(p.times.empty());
  EXPECT_LT(p.times.front() - started, 16700000);
  EXPECT_LT(stopped - p.times.back(), 16700000);
  EXPECT_LE(p.times.back(), stopped);
}

TEST_F(HeadPose, StopsWithoutASession) {
  start(60);
  clock_.advanceMs(1000);
  fake_xr::setHandles(0);
  EXPECT_LE(stopAndRead().times.size(), 60u);
}

TEST_F(HeadPose, SaysItIsRunningAtTheLowestRate) {
  start(1);
  clock_.advanceMs(2500);
  for (int i = 0; i < 80; ++i) {
    clock_.advanceMs(100);
    ASSERT_EQ(stats().state, ML2REC_STREAM_RUNNING) << i;
  }
  stopAndRead();
}

TEST_F(HeadPose, StartsAgainWithANewSession) {
  start(60);
  clock_.advanceMs(1000);
  fake_xr::setHandles(0);
  clock_.advanceMs(2000);
  const int64_t opened = ml2rec_clock_monotonic_ns();
  fake_xr::setHandles(0x66);
  clock_.advanceMs(1000);
  EXPECT_EQ(stats().frames_dropped, 0u);
  const Poses p = stopAndRead();
  size_t after = 0;
  for (size_t i = 0; i < p.times.size(); ++i) {
    if (i > 0) ASSERT_GT(p.times[i], p.times[i - 1]);
    if (p.queries[i] < opened) continue;
    ++after;
    EXPECT_GE(p.times[i], opened) << "the new session does not know it";
  }
  EXPECT_NEAR(static_cast<double>(after), 60, 8);
}

// What the sampler does, without its thread: it was held up, or the stream was stopped for a while.
class HeadPoseAlone : public ::testing::Test {
 protected:
  void SetUp() override {
    fake_xr::install();
    stream_.setBacklog(&backlog_);
    stream_.setConfigTime(ml2rec_clock_monotonic_ns());
    stream_.start();
  }
  // Returns the calls made in one wake.
  int wake(int64_t* next = nullptr) {
    const int before = fake_xr::gLocateCalls;
    const int64_t due = stream_.sample(ml2rec::SampleTime::now());
    if (next != nullptr) *next = due;
    return fake_xr::gLocateCalls - before;
  }
  ml2rec::ManualClock clock_;
  ml2rec::WriterBacklog backlog_{{}, 0, [] { return uint64_t{0}; }};
  ml2rec::HeadPoseStream stream_{1000};
};

TEST_F(HeadPoseAlone, CatchesUpInSmallSteps) {
  wake();
  clock_.advanceMs(400);
  int64_t next = 0;
  int calls = 0, wakes = 0;
  do {
    const int step = wake(&next);
    EXPECT_LE(step, 16);
    calls += step;
  } while (next <= ml2rec_clock_monotonic_ns() && ++wakes < 1000);
  EXPECT_NEAR(calls, 300, 2) << "every pose that is due by now";
}

// The runtime keeps half a second: what is older is lost, and counted.
TEST_F(HeadPoseAlone, CountsWhatItWasTooLateFor) {
  wake();
  clock_.advanceMs(2000);
  int64_t next = 0;
  do wake(&next);
  while (next <= ml2rec_clock_monotonic_ns());
  const auto& c = stream_.counters();
  EXPECT_EQ(c.framesIn, c.framesWritten + c.framesDropped);
  EXPECT_NEAR(static_cast<double>(c.framesDropped), 1550, 2);
  EXPECT_NEAR(static_cast<double>(c.framesWritten), 350, 2);
}

TEST_F(HeadPoseAlone, ASecondStartDoesNotCountThePause) {
  wake();
  clock_.advanceMs(200);
  wake();
  stream_.stopSource();
  stream_.drain();
  clock_.advanceMs(5000);
  EXPECT_EQ(stream_.start(), ML2REC_OK);
  clock_.advanceMs(50);
  EXPECT_EQ(wake(), 0);
  EXPECT_EQ(stream_.counters().framesDropped, 0u);
}

TEST_F(HeadPose, DoesNotKeepTheSamplerBusyWithoutASession) {
  start(60);
  clock_.advanceMs(300);
  fake_xr::setHandles(0);
  const int before = fake_xr::gTimespecToTimeCalls;
  clock_.advanceMs(1000);
  EXPECT_LE(fake_xr::gTimespecToTimeCalls - before, 110);
  EXPECT_EQ(stats().frames_dropped, 0u);
  stopAndRead();
}

TEST(HeadPoseRate, HasLimits) {
  ml2rec_session* s = nullptr;
  ASSERT_EQ(ml2rec_session_create(&s), ML2REC_OK);
  for (double rate : {0.0, -1.0, 0.5, 1001.0, std::nan("")}) {
    EXPECT_EQ(ml2rec_session_set_head_pose_rate(s, rate), ML2REC_ERR_INVALID_ARG) << rate;
  }
  ml2rec_session_destroy(s);
}

}  // namespace
