// An exception on a core thread fails the streams it concerns, and nothing else.
#include <functional>
#include <stdexcept>

#include "fake_file.h"
#include "fake_sensors.h"
#include "fake_video.h"
#include "sampler.h"
#include "session.h"
#include "xr_recording.h"

namespace {

class ThreadFailure : public XrRecording {
 protected:
  void TearDown() override {
    fake_xr::gLocateThrows = false;
    fake_xr::gConvertThrows = false;
    XrRecording::TearDown();
  }
  void start(const test_config::Config& config, int sleepers) {
    create(config);
    ASSERT_EQ(ml2rec_session_start(s_, path_.c_str()), ML2REC_OK);
    clock_.waitForSleepers(sleepers);
  }
  uint32_t state(const char* label) { return stats(label).state; }
};

TEST_F(ThreadFailure, OfOneSampledStreamLeavesTheOthers) {
  start(test_config::Config().xr(test_config::kHeadPose | test_config::kEyeGaze), 2);
  clock_.advanceMs(500);
  EXPECT_EQ(state("head_pose"), ML2REC_STREAM_RUNNING);
  fake_xr::gLocateThrows = true;
  clock_.advanceMs(500);
  fake_xr::gLocateThrows = false;
  const uint64_t gaze = stats("eye_gaze").frames_written, head = stats("head_pose").frames_written;
  clock_.advanceMs(1000);
  EXPECT_EQ(state("head_pose"), ML2REC_STREAM_FAILED);
  EXPECT_EQ(stats("head_pose").frames_written, head);
  EXPECT_EQ(state("eye_gaze"), ML2REC_STREAM_RUNNING);
  EXPECT_NEAR(static_cast<double>(stats("eye_gaze").frames_written - gaze), 60, 2);
}

TEST_F(ThreadFailure, OfTheSamplerFailsWhatItSamples) {
  start(test_config::Config().xr(test_config::kHeadPose | test_config::kEyeGaze), 2);
  clock_.advanceMs(500);
  fake_xr::gConvertThrows = true;
  clock_.advanceMs(100);
  fake_xr::gConvertThrows = false;
  clock_.advanceMs(2000);
  EXPECT_EQ(state("head_pose"), ML2REC_STREAM_FAILED);
  EXPECT_EQ(state("eye_gaze"), ML2REC_STREAM_FAILED);
  EXPECT_EQ(state("time_BOOTTIME"), ML2REC_STREAM_RUNNING);
}

TEST_F(ThreadFailure, OfATickLeavesTheOthers) {
  start(test_config::Config().xr(test_config::kTimePairs), 1);
  clock_.advanceMs(3000);
  fake_xr::gConvertThrows = true;
  clock_.advanceMs(1000);
  fake_xr::gConvertThrows = false;
  const uint64_t xr = stats("time_XR_TIME").frames_written, boot = stats("time_BOOTTIME").frames_written;
  clock_.advanceMs(3000);
  EXPECT_EQ(state("time_XR_TIME"), ML2REC_STREAM_FAILED);
  EXPECT_EQ(stats("time_XR_TIME").frames_written, xr);
  EXPECT_EQ(state("time_BOOTTIME"), ML2REC_STREAM_RUNNING);
  EXPECT_EQ(stats("time_BOOTTIME").frames_written, boot + 3);
}

TEST_F(ThreadFailure, OfTheSensorThreadFailsItsStreams) {
  fake_sensors::Options options;
  options.waitThrows = true;
  const fake_sensors::Install sensors(options);
  start(test_config::Config().imu().xr(test_config::kHeadPose), 2);
  clock_.advanceMs(1000);
  for (int i = 0; i < 1000 && state("imu_left_gyroscope") != ML2REC_STREAM_FAILED; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  EXPECT_EQ(state("imu_left_gyroscope"), ML2REC_STREAM_FAILED);
  EXPECT_EQ(state("imu_right_accelerometer"), ML2REC_STREAM_FAILED);
  EXPECT_EQ(state("head_pose"), ML2REC_STREAM_RUNNING);
}

TEST_F(ThreadFailure, OfAVideosThreadsFailsTheVideo) {
  for (const auto what : {&fake_video::Options::dequeueThrows, &fake_video::Options::cameraThrows}) {
    fake_video::Options options;
    options.*what = true;
    const fake_video::Install fakes(options);
    create(test_config::Config().video(test_config::kCv, "camera2").xr(test_config::kHeadPose));
    ASSERT_EQ(ml2rec_session_start(s_, path_.c_str()), ML2REC_OK);
    clock_.waitForSleepers(2);
    for (int i = 0; i < 1000 && state("rgb_cv") != ML2REC_STREAM_FAILED; ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    EXPECT_EQ(state("rgb_cv"), ML2REC_STREAM_FAILED);
    clock_.advanceMs(1000);
    EXPECT_EQ(state("head_pose"), ML2REC_STREAM_RUNNING);
    stop();
  }
}

// Its streams' last ticks do not run either: the stats do not call the recording cleanly stopped.
TEST_F(ThreadFailure, OfTheHousekeepingGivesNoCleanStop) {
  start(test_config::Config().xr(test_config::kTimePairs), 1);
  clock_.advanceMs(2000);
  clock_.failThread("ml2rec-maint");
  clock_.advanceMs(1000);
  EXPECT_EQ(state("stats"), ML2REC_STREAM_FAILED);
  EXPECT_EQ(state("time_XR_TIME"), ML2REC_STREAM_FAILED);
  const uint64_t stats = this->stats("stats").frames_written;
  ASSERT_EQ(ml2rec_session_stop(s_), ML2REC_OK);
  EXPECT_EQ(this->stats("stats").frames_written, stats);
  ml2rec_session_destroy(s_);
  s_ = nullptr;

  struct CleanStops : vrs::RecordFormatStreamPlayer {
    int records = 0, clean = 0;
    bool onDataLayoutRead(const vrs::CurrentRecord& r, size_t, vrs::DataLayout& dl) override {
      if (r.recordType != vrs::Record::Type::DATA) return true;
      ++records;
      clean += dl.findDataPieceValue<vrs::Bool>("clean_stop")->get() ? 1 : 0;
      return true;
    }
  };
  const CleanStops stops = read<CleanStops>("stats");
  EXPECT_GE(stops.records, 1);
  EXPECT_EQ(stops.clean, 0);
}

TEST_F(ThreadFailure, CloseAndSyncFailuresStillReleaseRecordingSlotAndReportIo) {
  // Throwing during the final disk sync must not terminate closeThread_ or leak the recording slot.
  fake_file::failSyncs(false);
  start(test_config::Config().xr(test_config::kTimePairs), 1);
  clock_.advanceMs(1000);
  fake_file::throwOnNextSync();
  EXPECT_EQ(ml2rec_session_stop(s_), ML2REC_ERR_IO);
  EXPECT_EQ(ml2rec_session_wait_closed(s_), ML2REC_ERR_IO);
  ml2rec_session_destroy(s_);
  s_ = nullptr;

  // Verify the global recording slot was released and a new session starts cleanly.
  const std::string secondPath = path_ + ".next";
  ml2rec::Session next;
  ASSERT_EQ(next.configure(test_config::Config().xr(test_config::kTimePairs).json().c_str()),
            ML2REC_OK);
  ASSERT_EQ(next.start(secondPath), ML2REC_OK);
  EXPECT_EQ(next.stop(), ML2REC_OK);
  std::remove(secondPath.c_str());
}

}  // namespace
