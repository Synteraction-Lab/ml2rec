// A pause of the app is a gap in the recording; a sleep of the device is told apart from it.
#include <algorithm>
#include <vector>

#include "xr_recording.h"

namespace {

struct Records : vrs::RecordFormatStreamPlayer {
  std::vector<double> times;
  bool onDataLayoutRead(const vrs::CurrentRecord& r, size_t, vrs::DataLayout&) override {
    if (r.recordType == vrs::Record::Type::DATA) times.push_back(r.timestamp);
    return true;
  }
};

struct States : vrs::RecordFormatStreamPlayer {
  struct State {
    int64_t t;
    std::string name, payload;
  };
  std::vector<State> all;
  bool onDataLayoutRead(const vrs::CurrentRecord& r, size_t, vrs::DataLayout& dl) override {
    if (r.recordType == vrs::Record::Type::DATA &&
        dl.findDataPieceValue<uint8_t>("kind")->get() == 3) {
      all.push_back({dl.findDataPieceValue<int64_t>("capture_timestamp_ns")->get(),
                     dl.findDataPieceString("name")->get(),
                     dl.findDataPieceString("payload_json")->get()});
    }
    return true;
  }
};

struct Ends : vrs::RecordFormatStreamPlayer {
  std::vector<int> reasons;
  std::vector<bool> clean;
  bool onDataLayoutRead(const vrs::CurrentRecord& r, size_t, vrs::DataLayout& dl) override {
    if (r.recordType == vrs::Record::Type::DATA) {
      reasons.push_back(dl.findDataPieceValue<uint8_t>("end_reason")->get());
      clean.push_back(dl.findDataPieceValue<vrs::Bool>("clean_stop")->get());
    }
    return true;
  }
};

class PauseTest : public XrRecording {
 protected:
  void start() {
    create(test_config::Config().stream("events"));
    ASSERT_EQ(ml2rec_session_start(s_, path_.c_str()), ML2REC_OK);
    clock_.waitForSleepers(1);
  }
  static bool has(const std::vector<double>& times, int64_t tNs) {
    return std::any_of(times.begin(), times.end(), [&](double t) {
      return std::abs(t - static_cast<double>(tNs) * 1e-9) < 1e-6;
    });
  }
};

TEST_F(PauseTest, PauseAndResumeWriteAPairOfEachClock) {
  start();
  clock_.advanceMs(300);
  const int64_t pausedAt = ml2rec_clock_monotonic_ns();
  EXPECT_EQ(ml2rec_session_pause(s_), ML2REC_OK);
  clock_.advanceMs(2500);
  const int64_t resumedAt = ml2rec_clock_monotonic_ns();
  int64_t asleep = -1;
  EXPECT_EQ(ml2rec_session_resume(s_, &asleep), ML2REC_OK);
  EXPECT_EQ(asleep, 0);
  clock_.advanceMs(100);
  stop();
  for (const char* clock : {"time_BOOTTIME", "time_REALTIME"}) {
    const std::vector<double> times = read<Records>(clock).times;
    EXPECT_TRUE(has(times, pausedAt)) << clock;
    EXPECT_TRUE(has(times, resumedAt)) << clock;
  }
  const auto states = read<States>("events").all;
  ASSERT_EQ(states.size(), 2u);
  EXPECT_EQ(states[0].t, pausedAt);
  EXPECT_EQ(states[0].name, "pause");
  EXPECT_EQ(states[1].t, resumedAt);
  EXPECT_EQ(states[1].name, "resume");
  EXPECT_EQ(states[1].payload, "");
}

TEST_F(PauseTest, ResumeTellsHowLongTheDeviceSlept) {
  start();
  clock_.advanceMs(300);
  EXPECT_EQ(ml2rec_session_pause(s_), ML2REC_OK);
  clock_.suspendNs(30000000000LL);
  clock_.advanceMs(20);
  int64_t asleep = 0;
  EXPECT_EQ(ml2rec_session_resume(s_, &asleep), ML2REC_OK);
  EXPECT_EQ(asleep, 30000000000LL);
  stop();
  const auto states = read<States>("events").all;
  ASSERT_EQ(states.size(), 2u);
  EXPECT_EQ(states[1].payload, "{\"asleep_s\": 30.000}");
}

// Unity's pause without a sleep, or a clock read a moment apart, moves nothing.
TEST_F(PauseTest, ABriefJumpIsNoSleep) {
  start();
  EXPECT_EQ(ml2rec_session_pause(s_), ML2REC_OK);
  clock_.suspendNs(50000000);
  clock_.advanceMs(20);
  int64_t asleep = -1;
  EXPECT_EQ(ml2rec_session_resume(s_, &asleep), ML2REC_OK);
  EXPECT_EQ(asleep, 0);
}

TEST_F(PauseTest, AResumeWithoutAPauseIsNothing) {
  start();
  int64_t asleep = -1;
  EXPECT_EQ(ml2rec_session_resume(s_, &asleep), ML2REC_OK);
  EXPECT_EQ(asleep, 0);
  EXPECT_EQ(ml2rec_session_pause(s_), ML2REC_OK);
  EXPECT_EQ(ml2rec_session_pause(s_), ML2REC_OK);
  clock_.advanceMs(20);
  stop();
  const auto states = read<States>("events").all;
  ASSERT_EQ(states.size(), 1u);
  EXPECT_EQ(states[0].name, "pause");
}

TEST_F(PauseTest, TheLastStatsRecordSaysTheAppStoppedTheRecording) {
  start();
  clock_.advanceMs(2500);
  stop();
  const Ends ends = read<Ends>("stats");
  ASSERT_GE(ends.reasons.size(), 3u);
  EXPECT_EQ(ends.reasons.back(), 1);
  EXPECT_TRUE(ends.clean.back());
  EXPECT_TRUE(
      std::all_of(ends.reasons.begin(), ends.reasons.end() - 1, [](int r) { return r == 0; }));
}

TEST_F(PauseTest, AStopAfterASleepSaysASleepEndedTheRecording) {
  start();
  clock_.advanceMs(1500);
  EXPECT_EQ(ml2rec_session_pause(s_), ML2REC_OK);
  clock_.suspendNs(60000000000LL);
  int64_t asleep = 0;
  EXPECT_EQ(ml2rec_session_resume(s_, &asleep), ML2REC_OK);
  EXPECT_GT(asleep, 0);
  EXPECT_EQ(ml2rec_session_stop_after_sleep(s_), ML2REC_OK);
  EXPECT_EQ(ml2rec_session_stop_after_sleep(s_), ML2REC_ERR_STATE);
  ml2rec_session_destroy(s_);
  s_ = nullptr;
  const Ends ends = read<Ends>("stats");
  ASSERT_FALSE(ends.reasons.empty());
  EXPECT_EQ(ends.reasons.back(), 2);
  EXPECT_TRUE(ends.clean.back());
}

TEST_F(PauseTest, IsRefusedWhenNotRecording) {
  create(test_config::Config().stream("events"));
  int64_t asleep = -1;
  EXPECT_EQ(ml2rec_session_pause(s_), ML2REC_ERR_STATE);
  EXPECT_EQ(ml2rec_session_resume(s_, &asleep), ML2REC_ERR_STATE);
  EXPECT_EQ(asleep, 0);
  EXPECT_EQ(ml2rec_session_resume(s_, nullptr), ML2REC_ERR_INVALID_ARG);
  ml2rec_session_destroy(s_);
  s_ = nullptr;
}

}  // namespace
