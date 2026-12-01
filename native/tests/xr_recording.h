// A recording of the fake runtime's streams, on a clock the test moves.
#pragma once

#include <gtest/gtest.h>

#include <unistd.h>

#include <cstdio>
#include <string>

#include <vrs/RecordFileReader.h>
#include <vrs/RecordFormatStreamPlayer.h>

#include "fake_openxr.h"
#include "manual_clock.h"
#include "ml2rec/ml2rec.h"

class XrRecording : public ::testing::Test {
 protected:
  // Returns once the housekeeping thread and the sampler wait.
  void start(uint32_t flags, double headPoseRateHz = 0) {
    create(flags);
    if (headPoseRateHz != 0) {
      ASSERT_EQ(ml2rec_session_set_head_pose_rate(s_, headPoseRateHz), ML2REC_OK);
    }
    ASSERT_EQ(ml2rec_session_start(s_, path_.c_str()), ML2REC_OK);
    clock_.waitForSleepers(2);
  }
  void create(uint32_t flags) {
    fake_xr::install();
    path_ = ::testing::TempDir() + "ml2rec_xr" + std::to_string(getpid()) + ".vrs";
    ASSERT_EQ(ml2rec_session_create(&s_), ML2REC_OK);
    ASSERT_EQ(ml2rec_session_enable_xr_streams(s_, flags), ML2REC_OK);
  }
  ml2rec_stream_stats stats(const std::string& label) {
    ml2rec_stream_stats st{};
    for (int32_t i = 0; i < ml2rec_session_stream_count(s_); ++i) {
      char name[64];
      ml2rec_session_stream_label(s_, i, name, sizeof(name));
      if (name == label) ml2rec_session_get_stats(s_, i, &st);
    }
    return st;
  }
  void stop() {
    EXPECT_EQ(ml2rec_session_stop(s_), ML2REC_OK);
    ml2rec_session_destroy(s_);
    s_ = nullptr;
  }
  template <typename Player>
  Player read(const std::string& label) {
    Player out;
    vrs::RecordFileReader reader;
    EXPECT_EQ(reader.openFile(path_), 0);
    for (auto id : reader.getStreams()) {
      if (reader.getTag(id, "label") == label) reader.setStreamPlayer(id, &out);
    }
    reader.readAllRecords();
    return out;
  }
  void TearDown() override {
    if (s_ != nullptr) stop();
    std::remove(path_.c_str());
  }

  ml2rec::ManualClock clock_;
  ml2rec_session* s_ = nullptr;
  std::string path_;
};
