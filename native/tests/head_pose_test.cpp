// The head pose stream against the fake runtime.
#include <gtest/gtest.h>

#include <map>
#include <string>
#include <unistd.h>
#include <vector>

#include <vrs/DataLayout.h>
#include <vrs/RecordFileReader.h>
#include <vrs/RecordFormatStreamPlayer.h>

#include "fake_openxr.h"
#include "manual_clock.h"
#include "ml2rec/ml2rec.h"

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

class HeadPose : public ::testing::Test {
 protected:
  void start(double rateHz) {
    fake_xr::install();
    path_ = ::testing::TempDir() + "ml2rec_head" + std::to_string(getpid()) + ".vrs";
    ASSERT_EQ(ml2rec_session_create(&s_), ML2REC_OK);
    ASSERT_EQ(ml2rec_session_enable_xr_streams(s_, ML2REC_XR_HEAD_POSE), ML2REC_OK);
    if (rateHz != 0) {
      ASSERT_EQ(ml2rec_session_set_head_pose_rate(s_, rateHz), ML2REC_OK);
    }
    ASSERT_EQ(ml2rec_session_start(s_, path_.c_str()), ML2REC_OK);
    clock_.waitForSleepers(2);
  }
  ml2rec_stream_stats stats() {
    ml2rec_stream_stats st{};
    ml2rec_session_get_stats(s_, 0, &st);
    return st;
  }
  Poses stopAndRead() {
    EXPECT_EQ(ml2rec_session_stop(s_), ML2REC_OK);
    ml2rec_session_destroy(s_);
    Poses out;
    vrs::RecordFileReader reader;
    EXPECT_EQ(reader.openFile(path_), 0);
    for (auto id : reader.getStreams()) {
      if (reader.getTag(id, "label") == "head_pose") reader.setStreamPlayer(id, &out);
    }
    reader.readAllRecords();
    std::remove(path_.c_str());
    return out;
  }
  ml2rec::ManualClock clock_;
  ml2rec_session* s_ = nullptr;
  std::string path_;
};

TEST_F(HeadPose, IsEvenlySpacedAndInThePast) {
  for (double rateHz : {0.0, 30.0, 200.0}) {
    start(rateHz);
    clock_.advanceMs(1000);
    const Poses p = stopAndRead();
    const double rate = rateHz != 0 ? rateHz : 60;
    EXPECT_EQ(p.nominalRateHz, rate);
    ASSERT_NEAR(static_cast<double>(p.times.size()), 0.9 * rate, 0.06 * rate + 1);
    for (size_t i = 0; i < p.times.size(); ++i) {
      if (i > 0) EXPECT_NEAR(p.times[i] - p.times[i - 1], 1e9 / rate, 1);
      EXPECT_GE(p.queries[i] - p.times[i], 100000000);
      EXPECT_LE(p.queries[i] - p.times[i], 200000000);
      EXPECT_EQ(p.xrTimes[i] - p.times[i], fake_xr::gXrOffsetNs);
      // The pose of the time asked for.
      const float yaw = fake_xr::headYaw(p.xrTimes[i]);
      EXPECT_NEAR(p.orientations[i].y(), std::sin(yaw / 2), 1e-4);
    }
  }
}

TEST_F(HeadPose, AsksSeveralTimesPerWake) {
  start(60);
  clock_.advanceMs(300);
  const int before = fake_xr::gLocateCalls;
  clock_.advanceMs(1000);
  EXPECT_NEAR(fake_xr::gLocateCalls - before, 60, 3);
  const Poses p = stopAndRead();
  std::map<int64_t, int> perQuery;
  for (int64_t q : p.queries) perQuery[q]++;
  EXPECT_LE(perQuery.size(), p.times.size() / 2);
}

// The runtime keeps half a second: what is older when the session comes back is lost, and counted.
TEST_F(HeadPose, CountsWhatItCouldNotAsk) {
  start(60);
  clock_.advanceMs(1000);
  fake_xr::setHandles(0);
  clock_.advanceMs(2000);
  fake_xr::setHandles(0x66);
  clock_.advanceMs(1000);
  const ml2rec_stream_stats st = stats();
  EXPECT_EQ(st.frames_in, st.frames_written + st.frames_dropped);
  EXPECT_NEAR(static_cast<double>(st.frames_dropped), 60 * (2.0 - 0.35), 6);
  const Poses p = stopAndRead();
  for (size_t i = 1; i < p.times.size(); ++i) ASSERT_GT(p.times[i], p.times[i - 1]);
}

TEST_F(HeadPose, WaitsForASessionWithoutCountingDrops) {
  start(60);
  fake_xr::setHandles(0);
  clock_.advanceMs(300);
  EXPECT_EQ(stats().frames_dropped, 0u);
  fake_xr::setHandles(0x77);
  clock_.advanceMs(300);
  EXPECT_EQ(stats().frames_dropped, 0u);
  EXPECT_GT(stats().frames_written, 5u);
  stopAndRead();
}

TEST_F(HeadPose, DoesNotKeepTheSamplerBusyWithoutASession) {
  start(60);
  clock_.advanceMs(300);
  fake_xr::setHandles(0);
  const int before = fake_xr::gTimespecToTimeCalls;
  clock_.advanceMs(1000);
  EXPECT_LE(fake_xr::gTimespecToTimeCalls - before, 110);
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
