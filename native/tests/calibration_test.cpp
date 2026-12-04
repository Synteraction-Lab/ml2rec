#include "fake_video.h"
#include "xr_reader.h"
#include "xr_recording.h"

namespace {

struct States : vrs::RecordFormatStreamPlayer {
  struct State {
    int64_t t;
    int fit, calibration;
    bool operator==(const State& o) const {
      return t == o.t && fit == o.fit && calibration == o.calibration;
    }
  };
  std::vector<State> all;
  bool onDataLayoutRead(const vrs::CurrentRecord& r, size_t, vrs::DataLayout& dl) override {
    if (r.recordType == vrs::Record::Type::DATA) {
      all.push_back({dl.findDataPieceValue<int64_t>("capture_timestamp_ns")->get(),
                     dl.findDataPieceValue<uint8_t>("headset_fit")->get(),
                     dl.findDataPieceValue<uint8_t>("eye_calibration")->get()});
    }
    return true;
  }
};

class CalibrationTest : public XrRecording {
 protected:
  void start() {
    create(test_config::Config().xr(test_config::kCalibration));
    ASSERT_EQ(ml2rec_session_start(s_, path_.c_str()), ML2REC_OK);
    clock_.waitForSleepers(1);
  }
};

TEST_F(CalibrationTest, RecordsTheStateAtTheStartAndEveryChange) {
  fake_xr::install();
  fake_xr::changeFit(XR_HEADSET_FIT_STATUS_BAD_FIT_ML);
  fake_xr::changeCalibration(XR_EYE_CALIBRATION_STATUS_COARSE_ML);
  clock_.advanceMs(500);
  start();
  const int64_t started = ml2rec_clock_monotonic_ns();
  clock_.advanceMs(1300);
  fake_xr::changeFit(XR_HEADSET_FIT_STATUS_GOOD_FIT_ML);
  const int64_t first = ml2rec_clock_monotonic_ns();
  clock_.advanceMs(100);
  fake_xr::changeCalibration(XR_EYE_CALIBRATION_STATUS_FINE_ML);
  const int64_t second = ml2rec_clock_monotonic_ns();
  clock_.advanceMs(5000);
  EXPECT_EQ(stats("calibration").state, ML2REC_STREAM_RUNNING);  // not lost: nothing changed
  fake_xr::changeFit(XR_HEADSET_FIT_STATUS_NOT_WORN_ML);  // just before the stop
  const int64_t third = ml2rec_clock_monotonic_ns();
  stop();
  const std::vector<States::State> expected{{started, 3, 2}, {first, 2, 2}, {second, 2, 3}, {third, 1, 3}};
  EXPECT_EQ(read<States>("calibration").all, expected);
}

TEST_F(CalibrationTest, AnEarlierChangeIsNotRepeated) {
  start();
  fake_xr::changeFit(XR_HEADSET_FIT_STATUS_GOOD_FIT_ML);
  stop();
  fake_xr::changeFit(XR_HEADSET_FIT_STATUS_NOT_WORN_ML);  // between two recordings
  start();
  clock_.advanceMs(1500);
  stop();
  const auto all = read<States>("calibration").all;
  ASSERT_EQ(all.size(), 1u);
  EXPECT_EQ(all[0].fit, 1);
}

TEST_F(CalibrationTest, CountsTheChangesThatFindNoRoom) {
  start();
  for (int i = 0; i < 40; ++i) {  // within a second: more than the queue holds
    fake_xr::changeFit(i % 2 == 0 ? XR_HEADSET_FIT_STATUS_GOOD_FIT_ML
                                  : XR_HEADSET_FIT_STATUS_BAD_FIT_ML);
  }
  clock_.advanceMs(1000);
  const ml2rec_stream_stats st = stats("calibration");
  EXPECT_EQ(st.frames_in, 41u);
  EXPECT_EQ(st.frames_written, 33u);
  EXPECT_EQ(st.frames_dropped, 8u);
  stop();
}

TEST_F(CalibrationTest, ANewInstanceIsUnknownUntilItReports) {
  fake_xr::install();
  fake_xr::changeFit(XR_HEADSET_FIT_STATUS_GOOD_FIT_ML);
  const int before = fake_xr::gCalibrationEnabled;
  const ml2rec_xr_handles handles{0x77, 0x2, 0x3, 0};
  ml2rec_xr_set_handles(&handles);
  EXPECT_EQ(fake_xr::gCalibrationEnabled, before + 1);
  EXPECT_EQ(ml2rec::XrReader::get().captureUserState().headsetFit, 0);
}

TEST_F(CalibrationTest, InitialStateStartsAtSessionStartWhenVideoStartIsSlow) {
  fake_xr::install();
  fake_xr::changeFit(XR_HEADSET_FIT_STATUS_NOT_WORN_ML);
  fake_xr::changeCalibration(XR_EYE_CALIBRATION_STATUS_FINE_ML);
  int64_t fitChangeAt = 0;
  fake_video::Options options;
  options.onEncoderStart = [&] {
    clock_.advanceMs(30);
    fake_xr::changeFit(XR_HEADSET_FIT_STATUS_GOOD_FIT_ML);
    fitChangeAt = ml2rec_clock_monotonic_ns();
    clock_.advanceMs(30);
  };
  fake_video::Install fakes(options);

  const int64_t t0 = ml2rec_clock_monotonic_ns();
  create(test_config::Config()
             .video(test_config::kCv, "buffer")
             .xr(test_config::kEyeGaze | test_config::kCalibration));
  ASSERT_EQ(ml2rec_session_start(s_, path_.c_str()), ML2REC_OK);
  clock_.waitForSleepers(3);  // housekeeping, sampler, encoder drain
  clock_.advanceMs(1200);
  stop();

  const auto all = read<States>("calibration").all;
  ASSERT_EQ(all.size(), 2u);
  EXPECT_EQ(all[0], (States::State{t0, 1, 3}));
  EXPECT_EQ(all[1], (States::State{fitChangeAt, 2, 3}));

  vrs::RecordFileReader reader;
  ASSERT_EQ(reader.openFile(path_), 0);
  int64_t firstGazeNs = 0;
  bool seenCalibrationConfig = false;
  bool calibrationDataBeforeConfig = false;
  for (const auto& rec : reader.getIndex()) {
    const std::string flavor = reader.getFlavor(rec.streamId);
    if (flavor == "magicleap2/calibration") {
      if (rec.recordType == vrs::Record::Type::CONFIGURATION) {
        seenCalibrationConfig = true;
      } else if (rec.recordType == vrs::Record::Type::DATA && !seenCalibrationConfig) {
        calibrationDataBeforeConfig = true;
      }
    }
    if (firstGazeNs == 0 && rec.recordType == vrs::Record::Type::DATA &&
        flavor == "magicleap2/eye_gaze") {
      firstGazeNs = static_cast<int64_t>(std::llround(rec.timestamp * 1e9));
    }
  }
  EXPECT_TRUE(seenCalibrationConfig);
  EXPECT_FALSE(calibrationDataBeforeConfig);
  ASSERT_GT(firstGazeNs, 0);
  EXPECT_GE(firstGazeNs, all[0].t);
}

}  // namespace
