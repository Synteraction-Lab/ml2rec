#include <gtest/gtest.h>

#include <signal.h>
#include <sys/resource.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

#include <vrs/DataLayout.h>
#include <vrs/RecordFileReader.h>
#include <vrs/RecordFormatStreamPlayer.h>

#include "fake_openxr.h"
#include "ml2rec/ml2rec.h"

namespace {

std::string tempPath(const char* name) {
  return std::string(::testing::TempDir()) + name + std::to_string(getpid()) + ".vrs";
}

struct Counts {
  std::map<vrs::StreamId, int> data;
  // Record times per stream, by record type.
  std::map<vrs::StreamId, std::vector<double>> dataTimes;
  std::map<vrs::StreamId, double> configTime;
  std::vector<float> eyeWidthMax;  // one per eye configuration record
};

class Collector : public vrs::RecordFormatStreamPlayer {
 public:
  explicit Collector(Counts& c) : c_(c) {}
  bool processRecordHeader(const vrs::CurrentRecord& r, vrs::DataReference& ref) override {
    if (r.recordType == vrs::Record::Type::CONFIGURATION) {
      c_.configTime.emplace(r.streamId, r.timestamp);  // the first one
    } else if (r.recordType == vrs::Record::Type::DATA) {
      c_.dataTimes[r.streamId].push_back(r.timestamp);
    }
    return RecordFormatStreamPlayer::processRecordHeader(r, ref);
  }
  bool onDataLayoutRead(const vrs::CurrentRecord& r, size_t, vrs::DataLayout& dl) override {
    if (r.recordType == vrs::Record::Type::CONFIGURATION) {
      auto* width = dl.findDataPieceValue<float>("eye_width_max");
      if (width != nullptr) c_.eyeWidthMax.push_back(width->get());
    }
    return true;
  }

 private:
  Counts& c_;
};

}  // namespace

TEST(Session, WritesEveryStreamAndReadsBack) {
  PFN_xrWaitFrame waitFrame = fake_xr::install();
  const std::string path = tempPath("ml2rec_session");
  ml2rec_session* s = nullptr;
  ASSERT_EQ(ml2rec_session_create(&s), ML2REC_OK);
  ASSERT_EQ(ml2rec_session_enable_xr_streams(s, ML2REC_XR_EYE_GAZE | ML2REC_XR_GAZE_BEHAVIOR |
                                                    ML2REC_XR_HEAD_POSE | ML2REC_XR_TIME_PAIRS),
            ML2REC_OK);
  ASSERT_EQ(ml2rec_session_start(s, path.c_str()), ML2REC_OK);

  const int64_t t0 = ml2rec_clock_monotonic_ns();
  for (int i = 0; i < 30; ++i) {
    fake_xr::gDisplayTime = ml2rec_clock_monotonic_ns() + fake_xr::kXrOffsetNs;
    XrFrameState state{XR_TYPE_FRAME_STATE};
    waitFrame(nullptr, nullptr, &state);
    ml2rec_frame_input in{};
    in.unity_frame_count = i;
    ASSERT_EQ(ml2rec_session_write_frame(s, &in), ML2REC_OK);
    std::this_thread::sleep_for(std::chrono::milliseconds(16));
  }
  const double seconds = static_cast<double>(ml2rec_clock_monotonic_ns() - t0) * 1e-9;
  ASSERT_EQ(ml2rec_session_stop(s), ML2REC_OK);
  ml2rec_session_destroy(s);

  vrs::RecordFileReader reader;
  ASSERT_EQ(reader.openFile(path), 0);
  EXPECT_EQ(reader.getTag("device_type"), "MagicLeap2");
  Counts counts;
  std::vector<std::unique_ptr<Collector>> players;
  for (auto id : reader.getStreams()) {
    players.push_back(std::make_unique<Collector>(counts));
    reader.setStreamPlayer(id, players.back().get());
    counts.data[id] = static_cast<int>(reader.getRecordCount(id, vrs::Record::Type::DATA));
  }
  reader.readAllRecords();
  auto count = [&](vrs::RecordableTypeId type, const std::string& flavor = {}) {
    int n = 0;
    for (auto& [id, c] : counts.data) {
      if (id.getTypeId() == type && reader.getFlavor(id) == flavor) n += c;
    }
    return n;
  };
  // Every sample of a 60 Hz tracker once, none before the configuration record, and no gap longer
  // than 1.5 periods. Samples reach the core 50 ms late, so the first and last few are missing.
  const int eyeRecords = count(vrs::RecordableTypeId::GazeRecordableClass, "magicleap2/eye_gaze");
  EXPECT_GE(eyeRecords, 60 * seconds - 8);
  EXPECT_LE(eyeRecords, 60 * seconds + 2);
  for (auto& [id, times] : counts.dataTimes) {
    EXPECT_GE(times.front(), counts.configTime[id]) << reader.getFlavor(id);
    if (reader.getFlavor(id) == "magicleap2/eye_gaze" || reader.getFlavor(id) == "magicleap2/gaze_behavior") {
      for (size_t i = 1; i < times.size(); ++i) {
        const double dt = times[i] - times[i - 1];
        EXPECT_GT(dt, 0.5 / 60) << reader.getFlavor(id) << " repeats a sample";
        EXPECT_LT(dt, 1.5 / 60) << reader.getFlavor(id) << " skips a sample";
      }
    }
  }
  EXPECT_GE(count(vrs::RecordableTypeId::GazeRecordableClass, "magicleap2/gaze_behavior"), 1);
  EXPECT_EQ(count(vrs::RecordableTypeId::PoseRecordableClass, "magicleap2/head"), 30);
  EXPECT_EQ(count(vrs::RecordableTypeId::EventRecordableClass, "ml2rec/unity_frame"), 30);
  EXPECT_GE(count(vrs::RecordableTypeId::TimeRecordableClass, "magicleap2/time"), 4);
  ASSERT_EQ(counts.eyeWidthMax.size(), 1u);
  EXPECT_FLOAT_EQ(counts.eyeWidthMax[0], 0.03f);
  std::remove(path.c_str());
}

TEST(Session, WritesEyeStaticDataThatArrivesLate) {
  fake_xr::install();
  fake_xr::gStaticDataFailures = 3;
  const std::string path = tempPath("ml2rec_static");
  ml2rec_session* s = nullptr;
  ASSERT_EQ(ml2rec_session_create(&s), ML2REC_OK);
  ASSERT_EQ(ml2rec_session_enable_xr_streams(s, ML2REC_XR_EYE_GAZE), ML2REC_OK);
  ASSERT_EQ(ml2rec_session_start(s, path.c_str()), ML2REC_OK);
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  ASSERT_EQ(ml2rec_session_stop(s), ML2REC_OK);
  ml2rec_session_destroy(s);

  vrs::RecordFileReader reader;
  ASSERT_EQ(reader.openFile(path), 0);
  Counts counts;
  Collector collector(counts);
  for (auto id : reader.getStreams()) {
    reader.setStreamPlayer(id, &collector);
  }
  reader.readAllRecords();
  ASSERT_EQ(counts.eyeWidthMax.size(), 2u);
  EXPECT_TRUE(std::isnan(counts.eyeWidthMax[0]));
  EXPECT_FLOAT_EQ(counts.eyeWidthMax[1], 0.03f);
  std::remove(path.c_str());
}

TEST(Session, ReportsAStreamThatGivesNoData) {
  PFN_xrWaitFrame waitFrame = fake_xr::install();
  fake_xr::gEyeTrackerDenied = true;
  ml2rec_xr_handles handles{0x1, 0x7, 0x3, 0};  // a new session, so the tracker is created again
  ml2rec_xr_set_handles(&handles);
  const std::string path = tempPath("ml2rec_nodata");
  ml2rec_session* s = nullptr;
  ASSERT_EQ(ml2rec_session_create(&s), ML2REC_OK);
  ASSERT_EQ(ml2rec_session_enable_xr_streams(s, ML2REC_XR_EYE_GAZE | ML2REC_XR_HEAD_POSE),
            ML2REC_OK);
  EXPECT_EQ(ml2rec_session_stream_count(s), 0);
  ASSERT_EQ(ml2rec_session_start(s, path.c_str()), ML2REC_OK);

  std::map<std::string, int32_t> index;
  const int32_t count = ml2rec_session_stream_count(s);
  for (int32_t i = 0; i < count; ++i) {
    char label[64];
    ASSERT_EQ(ml2rec_session_stream_label(s, i, label, sizeof(label)), ML2REC_OK);
    index[label] = i;
  }
  ASSERT_TRUE(index.count("eye_gaze"));
  ASSERT_TRUE(index.count("head_pose"));
  char tiny[4];
  EXPECT_EQ(ml2rec_session_stream_label(s, index["eye_gaze"], tiny, sizeof(tiny)),
            ML2REC_ERR_INVALID_ARG);
  EXPECT_EQ(ml2rec_session_stream_label(s, count, tiny, sizeof(tiny)), ML2REC_ERR_INVALID_ARG);

  auto state = [&](const char* label) {
    ml2rec_stream_stats st{};
    EXPECT_EQ(ml2rec_session_get_stats(s, index[label], &st), ML2REC_OK);
    return st.state;
  };
  auto run = [&](int ms) {
    for (int i = 0; i < ms / 16; ++i) {
      fake_xr::gDisplayTime = ml2rec_clock_monotonic_ns() + fake_xr::kXrOffsetNs;
      XrFrameState frameState{XR_TYPE_FRAME_STATE};
      waitFrame(nullptr, nullptr, &frameState);
      ml2rec_frame_input in{};
      ml2rec_session_write_frame(s, &in);
      std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
  };
  run(500);
  EXPECT_EQ(state("eye_gaze"), ML2REC_STREAM_RUNNING);  // still within the start-up time
  run(3500);
  EXPECT_EQ(state("eye_gaze"), ML2REC_STREAM_NO_DATA);
  EXPECT_EQ(state("head_pose"), ML2REC_STREAM_RUNNING);
  ml2rec_stream_stats headStats{};
  ml2rec_session_get_stats(s, index["head_pose"], &headStats);
  EXPECT_GE(headStats.bytes_written, 80 * headStats.frames_written);
  EXPECT_EQ(state("stats"), ML2REC_STREAM_RUNNING);

  fake_xr::gEyeTrackerDenied = false;  // the permission is granted while recording
  run(3000);
  EXPECT_EQ(state("eye_gaze"), ML2REC_STREAM_RUNNING);
  ASSERT_EQ(ml2rec_session_stop(s), ML2REC_OK);
  ml2rec_session_destroy(s);
  std::remove(path.c_str());
}

TEST(Session, WithoutEyeStreamsTheTrackerIsNotStarted) {
  PFN_xrWaitFrame waitFrame = fake_xr::install();
  ml2rec_xr_handles handles{0x1, 0x9, 0x3, 0};  // a new session: no tracker yet
  ml2rec_xr_set_handles(&handles);
  fake_xr::gEyeTrackersCreated = 0;
  const std::string path = tempPath("ml2rec_headonly");
  ml2rec_session* s = nullptr;
  ASSERT_EQ(ml2rec_session_create(&s), ML2REC_OK);
  ASSERT_EQ(ml2rec_session_enable_xr_streams(s, ML2REC_XR_HEAD_POSE), ML2REC_OK);
  ASSERT_EQ(ml2rec_session_start(s, path.c_str()), ML2REC_OK);
  for (int i = 0; i < 5; ++i) {
    fake_xr::gDisplayTime = ml2rec_clock_monotonic_ns() + fake_xr::kXrOffsetNs;
    XrFrameState state{XR_TYPE_FRAME_STATE};
    waitFrame(nullptr, nullptr, &state);
    ml2rec_frame_input in{};
    ASSERT_EQ(ml2rec_session_write_frame(s, &in), ML2REC_OK);
  }
  EXPECT_EQ(fake_xr::gEyeTrackersCreated, 0);
  ml2rec_stream_stats st{};
  ASSERT_EQ(ml2rec_session_get_stats(s, 0, &st), ML2REC_OK);
  EXPECT_EQ(st.frames_written, 5u);
  ASSERT_EQ(ml2rec_session_stop(s), ML2REC_OK);
  ml2rec_session_destroy(s);
  std::remove(path.c_str());
}

TEST(Session, CallsNothingInADestroyedInstance) {
  PFN_xrWaitFrame waitFrame = fake_xr::install();
  const std::string path = tempPath("ml2rec_instance");
  ml2rec_session* s = nullptr;
  ASSERT_EQ(ml2rec_session_create(&s), ML2REC_OK);
  ASSERT_EQ(ml2rec_session_enable_xr_streams(s, ML2REC_XR_EYE_GAZE | ML2REC_XR_HEAD_POSE |
                                                    ML2REC_XR_TIME_PAIRS),
            ML2REC_OK);
  ASSERT_EQ(ml2rec_session_start(s, path.c_str()), ML2REC_OK);
  auto run = [&] {
    for (int i = 0; i < 10; ++i) {
      fake_xr::gDisplayTime = ml2rec_clock_monotonic_ns() + fake_xr::kXrOffsetNs;
      XrFrameState state{XR_TYPE_FRAME_STATE};
      waitFrame(nullptr, nullptr, &state);
      ml2rec_frame_input in{};
      ml2rec_session_write_frame(s, &in);
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
  };
  run();
  ml2rec_xr_handles none{};
  ml2rec_xr_set_handles(&none);
  fake_xr::gInstanceAlive = false;
  run();
  EXPECT_EQ(fake_xr::gCallsAfterDestroy, 0);
  fake_xr::gInstanceAlive = true;
  fake_xr::install();  // a new instance: the eye stream goes on
  ml2rec_stream_stats before{}, after{};
  ml2rec_session_get_stats(s, 0, &before);
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  ml2rec_session_get_stats(s, 0, &after);
  EXPECT_GT(after.frames_written, before.frames_written);
  ASSERT_EQ(ml2rec_session_stop(s), ML2REC_OK);
  ml2rec_session_destroy(s);
  std::remove(path.c_str());
}

TEST(Session, StopsOnAnotherThreadWhileStatsAreRead) {
  fake_xr::install();
  const std::string path = tempPath("ml2rec_stop");
  ml2rec_session* s = nullptr;
  ASSERT_EQ(ml2rec_session_create(&s), ML2REC_OK);
  ASSERT_EQ(ml2rec_session_enable_xr_streams(s, ML2REC_XR_EYE_GAZE), ML2REC_OK);
  ASSERT_EQ(ml2rec_session_start(s, path.c_str()), ML2REC_OK);
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  std::atomic<int> result{1};
  std::thread stopper([&] { result = ml2rec_session_stop(s); });
  ml2rec_stream_stats st{};
  ml2rec_frame_input in{};
  while (result == 1) {
    for (int32_t i = 0; i < ml2rec_session_stream_count(s); ++i) {
      EXPECT_EQ(ml2rec_session_get_stats(s, i, &st), ML2REC_OK);
    }
  }
  stopper.join();
  EXPECT_EQ(result.load(), ML2REC_OK);
  EXPECT_EQ(ml2rec_session_write_frame(s, &in), ML2REC_ERR_STATE);
  ml2rec_session_destroy(s);

  vrs::RecordFileReader reader;
  EXPECT_EQ(reader.openFile(path), 0);
  EXPECT_FALSE(reader.getIndex().empty());
  std::remove(path.c_str());
}

TEST(Session, RejectsConfigurationAfterStart) {
  const std::string path = tempPath("ml2rec_state");
  ml2rec_session* s = nullptr;
  ASSERT_EQ(ml2rec_session_create(&s), ML2REC_OK);
  ASSERT_EQ(ml2rec_session_start(s, path.c_str()), ML2REC_OK);
  EXPECT_EQ(ml2rec_session_set_tag(s, "late", "x"), ML2REC_ERR_STATE);
  EXPECT_EQ(ml2rec_session_enable_xr_streams(s, ML2REC_XR_HEAD_POSE), ML2REC_ERR_STATE);
  EXPECT_EQ(ml2rec_session_stop(s), ML2REC_OK);
  EXPECT_EQ(ml2rec_session_stop(s), ML2REC_ERR_STATE);
  ml2rec_session_destroy(s);
  std::remove(path.c_str());
}
