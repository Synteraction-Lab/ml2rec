// The rendered pose stream against the fake runtime.
#include <gtest/gtest.h>

#include <unistd.h>

#include <string>
#include <thread>
#include <vector>

#include <vrs/DataLayout.h>
#include <vrs/RecordFileReader.h>
#include <vrs/RecordFormatStreamPlayer.h>

#include "fake_openxr.h"
#include "manual_clock.h"
#include "ml2rec/ml2rec.h"
#include "spsc_queue.h"

namespace {

struct Rendered : vrs::RecordFormatStreamPlayer {
  std::vector<int64_t> times, submits;
  std::vector<bool> inAppSpace;
  std::vector<float> leftX, rightX, fov;
  std::vector<vrs::Point4Df> orientations;
  bool onDataLayoutRead(const vrs::CurrentRecord& r, size_t, vrs::DataLayout& dl) override {
    if (r.recordType != vrs::Record::Type::DATA) return true;
    times.push_back(dl.findDataPieceValue<int64_t>("capture_timestamp_ns")->get());
    submits.push_back(dl.findDataPieceValue<int64_t>("submit_timestamp_ns")->get());
    inAppSpace.push_back(dl.findDataPieceValue<vrs::Bool>("in_app_space")->get());
    leftX.push_back(dl.findDataPieceValue<vrs::Point3Df>("T_world_leftview_txyz_m")->get().x());
    rightX.push_back(dl.findDataPieceValue<vrs::Point3Df>("T_world_rightview_txyz_m")->get().x());
    orientations.push_back(dl.findDataPieceValue<vrs::Point4Df>("T_world_leftview_qxyzw")->get());
    dl.findDataPieceArray<float>("leftview_fov_left_right_up_down_rad", 4)->get(fov);
    return true;
  }
};

class RenderedPose : public ::testing::Test {
 protected:
  void start(uint32_t flags = ML2REC_XR_RENDERED_POSE) {
    fake_xr::install();
    path_ = ::testing::TempDir() + "ml2rec_rendered" + std::to_string(getpid()) + ".vrs";
    ASSERT_EQ(ml2rec_session_create(&s_), ML2REC_OK);
    ASSERT_EQ(ml2rec_session_enable_xr_streams(s_, flags), ML2REC_OK);
    ASSERT_EQ(ml2rec_session_start(s_, path_.c_str()), ML2REC_OK);
  }
  ml2rec_stream_stats stats() {
    ml2rec_stream_stats st{};
    ml2rec_session_get_stats(s_, 0, &st);
    return st;
  }
  Rendered stopAndRead() {
    EXPECT_EQ(ml2rec_session_stop(s_), ML2REC_OK);
    ml2rec_session_destroy(s_);
    Rendered out;
    vrs::RecordFileReader reader;
    EXPECT_EQ(reader.openFile(path_), 0);
    for (auto id : reader.getStreams()) {
      if (reader.getTag(id, "label") == "rendered_pose") reader.setStreamPlayer(id, &out);
    }
    reader.readAllRecords();
    std::remove(path_.c_str());
    return out;
  }
  ml2rec::ManualClock clock_;
  ml2rec_session* s_ = nullptr;
  std::string path_;
};

TEST_F(RenderedPose, IsWhatTheAppSubmitted) {
  start();
  clock_.waitForSleepers(2);
  const int ended = fake_xr::gFramesEnded;
  std::vector<int64_t> display, submitted;
  for (int i = 0; i < 60; ++i) {
    submitted.push_back(ml2rec_clock_monotonic_ns());
    display.push_back(submitted.back() + 30000000);
    fake_xr::endFrame(display.back());
    clock_.advanceMs(16);
  }
  EXPECT_EQ(fake_xr::gFramesEnded - ended, 60) << "the runtime must get every frame";
  const Rendered r = stopAndRead();
  EXPECT_EQ(r.times, display);
  EXPECT_EQ(r.submits, submitted);
  for (size_t i = 0; i < r.times.size(); ++i) {
    EXPECT_TRUE(r.inAppSpace[i]);
    EXPECT_FLOAT_EQ(r.leftX[i], -fake_xr::kHalfEyeDistanceM);
    EXPECT_FLOAT_EQ(r.rightX[i], fake_xr::kHalfEyeDistanceM);
    EXPECT_NEAR(r.orientations[i].y(),
                std::sin(fake_xr::headYaw(r.times[i] + fake_xr::gXrOffsetNs) / 2), 1e-4);
  }
  EXPECT_EQ(r.fov, (std::vector<float>{-0.6f, 0.5f, 0.4f, -0.3f}));
}

TEST_F(RenderedPose, IsRecordedWhenXrTimeIsTheMonotonicClock) {
  fake_xr::gXrOffsetNs = 0;
  start();
  clock_.waitForSleepers(2);
  clock_.advanceMs(20);
  const int64_t display = ml2rec_clock_monotonic_ns() + 30000000;
  fake_xr::endFrame(display);
  clock_.advanceMs(20);
  const Rendered r = stopAndRead();
  fake_xr::gXrOffsetNs = fake_xr::kXrOffsetNs;
  EXPECT_EQ(r.times, std::vector<int64_t>{display});
}

TEST_F(RenderedPose, SaysWhenAnotherSpaceWasUsed) {
  start();
  clock_.waitForSleepers(2);
  clock_.advanceMs(20);
  fake_xr::endFrame(ml2rec_clock_monotonic_ns() + 30000000, 0x99);
  clock_.advanceMs(20);
  const Rendered r = stopAndRead();
  ASSERT_EQ(r.inAppSpace.size(), 1u);
  EXPECT_FALSE(r.inAppSpace[0]);
}

TEST_F(RenderedPose, TheLastFramesAreWrittenAtTheStop) {
  start();
  clock_.waitForSleepers(2);
  clock_.advanceMs(20);
  for (int i = 0; i < 5; ++i) fake_xr::endFrame(ml2rec_clock_monotonic_ns() + 30000000 + i);
  EXPECT_EQ(stopAndRead().times.size(), 5u);
}

TEST_F(RenderedPose, FramesThatFindNoRoomAreCounted) {
  start();
  clock_.waitForSleepers(2);
  clock_.advanceMs(20);
  for (int i = 0; i < 100; ++i) fake_xr::endFrame(ml2rec_clock_monotonic_ns() + 30000000 + i);
  clock_.advanceMs(20);
  EXPECT_EQ(stats().frames_in, 100u);
  EXPECT_EQ(stats().frames_written, 64u);
  EXPECT_EQ(stats().frames_dropped, 36u);
  stopAndRead();
}

TEST_F(RenderedPose, NothingWaitsBeforeARecordingOrForAnOldSession) {
  start();
  clock_.waitForSleepers(2);
  clock_.advanceMs(20);
  stopAndRead();
  for (int i = 0; i < 10; ++i) fake_xr::endFrame(ml2rec_clock_monotonic_ns() + 30000000 + i);
  start();
  clock_.waitForSleepers(2);
  clock_.advanceMs(20);
  fake_xr::endFrame(ml2rec_clock_monotonic_ns() + 30000000);
  fake_xr::setHandles(0x88);
  clock_.advanceMs(20);
  EXPECT_EQ(stats().frames_written, 0u);
  stopAndRead();
}

TEST_F(RenderedPose, IsHandedOverFromTheAppsRenderThread) {
  start(ML2REC_XR_RENDERED_POSE | ML2REC_XR_EYE_GAZE);
  clock_.waitForSleepers(2);
  std::thread render([&] {
    fake_xr::ForbidCalls forbid;
    for (int i = 0; i < 2000; ++i) fake_xr::endFrame(ml2rec_clock_monotonic_ns() + 30000000 + i);
    EXPECT_EQ(fake_xr::gForbiddenCalls, 0);
  });
  for (int i = 0; i < 50; ++i) clock_.advanceMs(4);
  render.join();
  clock_.advanceMs(40);
  ml2rec_stream_stats st{};
  for (int32_t i = 0; i < ml2rec_session_stream_count(s_); ++i) {
    char label[64];
    ml2rec_session_stream_label(s_, i, label, sizeof(label));
    if (std::string(label) == "rendered_pose") ml2rec_session_get_stats(s_, i, &st);
  }
  EXPECT_GT(st.frames_written, 0u);
  EXPECT_EQ(st.frames_in, st.frames_written + st.frames_dropped);
  stopAndRead();
}

TEST(SpscQueue, KeepsTheOrderBetweenTwoThreads) {
  ml2rec::SpscQueue<int, 8> queue;
  std::thread producer([&] {
    for (int i = 0; i < 100000; ++i) {
      while (!queue.push(i)) std::this_thread::yield();
    }
  });
  for (int i = 0; i < 100000; ++i) {
    int value = -1;
    while (!queue.pop(&value)) std::this_thread::yield();
    ASSERT_EQ(value, i);
  }
  producer.join();
}

}  // namespace
