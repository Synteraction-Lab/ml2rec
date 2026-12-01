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
#include "manual_clock.h"
#include "ml2rec/ml2rec.h"

namespace {

std::string tempPath(const char* name) {
  return std::string(::testing::TempDir()) + name + std::to_string(getpid()) + ".vrs";
}

// A fake H.265 access unit: a start code and a NAL header of the given type.
std::vector<uint8_t> fakeNal(int type, size_t size) {
  std::vector<uint8_t> d(size, 0xAB);
  d[0] = 0, d[1] = 0, d[2] = 0, d[3] = 1;
  d[4] = static_cast<uint8_t>(type << 1);
  d[5] = 1;
  return d;
}

struct Counts {
  std::map<vrs::StreamId, int> data;
  std::vector<double> videoTimes;
  std::vector<uint32_t> keyIndex;
  // Record times per stream, by record type.
  std::map<vrs::StreamId, std::vector<double>> dataTimes;
  std::map<vrs::StreamId, double> configTime;
  std::map<std::string, uint32_t> bitrateBps;  // by stream flavor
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
      auto* bitrate = dl.findDataPieceValue<uint32_t>("bitrate_bps");
      if (bitrate != nullptr) c_.bitrateBps[r.fileReader->getFlavor(r.streamId)] = bitrate->get();
      auto* width = dl.findDataPieceValue<float>("eye_width_max");
      if (width != nullptr) c_.eyeWidthMax.push_back(width->get());
    }
    if (r.recordType == vrs::Record::Type::DATA &&
        r.streamId.getTypeId() == vrs::RecordableTypeId::RgbCameraRecordableClass) {
      auto* idx = dl.findDataPieceValue<uint32_t>("image_key_frame_index");
      if (idx != nullptr) c_.keyIndex.push_back(idx->get());
      c_.videoTimes.push_back(r.timestamp);
    }
    return true;
  }

 private:
  Counts& c_;
};

// A CV stream whose encoded frames the test writes itself.
int32_t addEncodedCv(ml2rec_session* s) {
  ml2rec_video_config vc{};
  vc.kind = ML2REC_VIDEO_RGB_CV;
  vc.source = ML2REC_SOURCE_ENCODED;
  vc.codec = ML2REC_CODEC_H265;
  vc.width = 64;
  vc.height = 64;
  vc.fps = 30;
  int32_t id = -1;
  EXPECT_EQ(ml2rec_session_add_video(s, &vc, &id), ML2REC_OK);
  return id;
}

void writeEncoded(ml2rec_session* s, int32_t stream, uint32_t bytes) {
  static const std::vector<uint8_t> payload(1 << 16, 0x5a);
  ml2rec_encoded_frame f{};
  f.capture_t_ns = ml2rec_clock_monotonic_ns();
  f.data = payload.data();
  f.size = bytes;
  f.is_keyframe = 1;
  ml2rec_video_write_encoded(s, stream, &f);
}

// The housekeeping thread and the sampler.
constexpr int kThreads = 2;

// One Unity frame: the runtime predicts its display, the app records it, 16 ms go by.
void unityFrame(ml2rec_session* s, PFN_xrWaitFrame waitFrame, ml2rec::ManualClock& clock) {
  fake_xr::waitForFrame(waitFrame, ml2rec_clock_monotonic_ns());
  ml2rec_frame_input in{};
  EXPECT_EQ(ml2rec_session_write_frame(s, &in), ML2REC_OK);
  clock.advanceMs(16);
}

}  // namespace

TEST(Session, WritesEveryStreamAndReadsBack) {
  ml2rec::ManualClock clock;
  PFN_xrWaitFrame waitFrame = fake_xr::install();
  const std::string path = tempPath("ml2rec_session");
  ml2rec_session* s = nullptr;
  ASSERT_EQ(ml2rec_session_create(&s), ML2REC_OK);
  ASSERT_EQ(ml2rec_session_enable_xr_streams(s, ML2REC_XR_EYE_GAZE | ML2REC_XR_GAZE_BEHAVIOR |
                                                    ML2REC_XR_HEAD_POSE | ML2REC_XR_TIME_PAIRS),
            ML2REC_OK);
  ml2rec_video_config vc{};
  vc.kind = ML2REC_VIDEO_RGB_CV;
  vc.source = ML2REC_SOURCE_ENCODED;
  vc.codec = ML2REC_CODEC_H265;
  vc.width = 64;
  vc.height = 48;
  vc.fps = 30;
  int32_t video = -1;
  ASSERT_EQ(ml2rec_session_add_video(s, &vc, &video), ML2REC_OK);
  ASSERT_EQ(ml2rec_session_start(s, path.c_str()), ML2REC_OK);
  clock.waitForSleepers(kThreads);

  const int64_t t0 = ml2rec_clock_monotonic_ns();
  const std::vector<uint8_t> key = fakeNal(32, 200), delta = fakeNal(1, 100);
  for (int i = 0; i < 30; ++i) {
    unityFrame(s, waitFrame, clock);
    ml2rec_encoded_frame f{};
    f.capture_t_ns = t0 + i * 33333333LL;
    f.frame_number = i;
    const auto& d = i % 10 == 0 ? key : delta;
    f.data = d.data();
    f.size = static_cast<uint32_t>(d.size());
    f.is_keyframe = i % 10 == 0;
    ASSERT_EQ(ml2rec_video_write_encoded(s, video, &f), ML2REC_OK);
  }
  // A frame older than the last one must be dropped, not written out of order.
  ml2rec_encoded_frame late{};
  late.capture_t_ns = t0;
  late.data = delta.data();
  late.size = static_cast<uint32_t>(delta.size());
  ASSERT_EQ(ml2rec_video_write_encoded(s, video, &late), ML2REC_OK);
  ml2rec_stream_stats st{};
  ASSERT_EQ(ml2rec_session_get_stats(s, video, &st), ML2REC_OK);
  EXPECT_EQ(st.frames_written, 30u);
  EXPECT_EQ(st.frames_dropped, 1u);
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
  // Every sample of a 60 Hz tracker once, none before the configuration record, and no gap.
  // Samples reach the core 50 ms late, so the first and last few are missing.
  const int eyeRecords = count(vrs::RecordableTypeId::GazeRecordableClass, "magicleap2/eye_gaze");
  EXPECT_GE(eyeRecords, 60 * seconds - 4);
  EXPECT_LE(eyeRecords, 60 * seconds);
  for (auto& [id, times] : counts.dataTimes) {
    EXPECT_GE(times.front(), counts.configTime[id]) << reader.getFlavor(id);
    if (reader.getFlavor(id) == "magicleap2/eye_gaze" || reader.getFlavor(id) == "magicleap2/gaze_behavior") {
      for (size_t i = 1; i < times.size(); ++i) {
        const double dt = times[i] - times[i - 1];
        EXPECT_NEAR(dt, 1.0 / 60, 1e-5) << reader.getFlavor(id) << " repeats or skips a sample";
      }
    }
  }
  EXPECT_GE(count(vrs::RecordableTypeId::GazeRecordableClass, "magicleap2/gaze_behavior"), 1);
  // Evenly spaced, up to the stop.
  const int headRecords = count(vrs::RecordableTypeId::PoseRecordableClass, "magicleap2/head");
  EXPECT_GE(headRecords, 60 * seconds - 4);
  EXPECT_LE(headRecords, 60 * seconds + 1);
  EXPECT_EQ(count(vrs::RecordableTypeId::RgbCameraRecordableClass, "magicleap2/rgb_cv"), 30);
  EXPECT_EQ(count(vrs::RecordableTypeId::EventRecordableClass, "ml2rec/unity_frame"), 30);
  EXPECT_GE(count(vrs::RecordableTypeId::TimeRecordableClass, "magicleap2/time"), 4);
  ASSERT_EQ(counts.eyeWidthMax.size(), 2u);  // the second once the tracker runs
  EXPECT_FLOAT_EQ(counts.eyeWidthMax[1], 0.03f);
  ASSERT_EQ(counts.keyIndex.size(), 30u);
  for (size_t i = 0; i < counts.keyIndex.size(); ++i) {
    EXPECT_EQ(counts.keyIndex[i], i % 10);
  }
  std::remove(path.c_str());
}

TEST(Session, WritesEyeStaticDataThatArrivesLate) {
  ml2rec::ManualClock clock;
  fake_xr::install();
  fake_xr::gStaticDataFailures = 3;
  const std::string path = tempPath("ml2rec_static");
  ml2rec_session* s = nullptr;
  ASSERT_EQ(ml2rec_session_create(&s), ML2REC_OK);
  ASSERT_EQ(ml2rec_session_enable_xr_streams(s, ML2REC_XR_EYE_GAZE), ML2REC_OK);
  ASSERT_EQ(ml2rec_session_start(s, path.c_str()), ML2REC_OK);
  clock.waitForSleepers(kThreads);
  clock.advanceMs(300);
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

TEST(Session, SavesTheBitrateItUses) {
  const std::string path = tempPath("ml2rec_bitrate");
  ml2rec_session* s = nullptr;
  ASSERT_EQ(ml2rec_session_create(&s), ML2REC_OK);
  ml2rec_video_config vc{};
  vc.kind = ML2REC_VIDEO_RGB_CV;
  vc.source = ML2REC_SOURCE_CAMERA2;
  vc.codec = ML2REC_CODEC_H265;
  vc.width = 1440;
  vc.height = 1080;
  vc.fps = 30;
  int32_t id = -1;
  ASSERT_EQ(ml2rec_session_add_video(s, &vc, &id), ML2REC_OK);  // the default for 1440x1080 at 30
  vc.kind = ML2REC_VIDEO_RGB_MR;
  vc.bitrate_bps = 20000000;
  ASSERT_EQ(ml2rec_session_add_video(s, &vc, &id), ML2REC_OK);
  vc.bitrate_bps = 0x80000000u;  // what a negative C# value would become
  EXPECT_EQ(ml2rec_session_add_video(s, &vc, &id), ML2REC_ERR_INVALID_ARG);
  // The host has no encoder; the session still writes the configuration records.
  ASSERT_EQ(ml2rec_session_start(s, path.c_str()), ML2REC_ERR_UNSUPPORTED);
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
  EXPECT_NEAR(counts.bitrateBps["magicleap2/rgb_cv"], 10000000, 1);
  EXPECT_EQ(counts.bitrateBps["magicleap2/rgb_mr"], 20000000u);
  std::remove(path.c_str());
}

TEST(Session, ReportsAStreamThatGivesNoSample) {
  ml2rec::ManualClock clock;
  PFN_xrWaitFrame waitFrame = fake_xr::install();
  fake_xr::gEyeTrackerDenied = true;
  fake_xr::setHandles(0x7);  // a new session, so the tracker is created again
  const std::string path = tempPath("ml2rec_nodata");
  ml2rec_session* s = nullptr;
  ASSERT_EQ(ml2rec_session_create(&s), ML2REC_OK);
  ASSERT_EQ(ml2rec_session_enable_xr_streams(s, ML2REC_XR_EYE_GAZE | ML2REC_XR_HEAD_POSE),
            ML2REC_OK);
  EXPECT_EQ(ml2rec_session_stream_count(s), 0);
  ASSERT_EQ(ml2rec_session_start(s, path.c_str()), ML2REC_OK);
  clock.waitForSleepers(kThreads);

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
      unityFrame(s, waitFrame, clock);
    }
  };
  run(500);
  EXPECT_EQ(state("eye_gaze"), ML2REC_STREAM_WAITING);
  run(3500);
  EXPECT_EQ(state("eye_gaze"), ML2REC_STREAM_WAITING);
  EXPECT_EQ(state("head_pose"), ML2REC_STREAM_RUNNING);
  ml2rec_stream_stats headStats{};
  ml2rec_session_get_stats(s, index["head_pose"], &headStats);
  EXPECT_GE(headStats.bytes_written, 80 * headStats.frames_written);
  EXPECT_EQ(state("stats"), ML2REC_STREAM_RUNNING);

  fake_xr::gEyeTrackerDenied = false;  // the permission is granted while recording
  run(3000);
  EXPECT_EQ(state("eye_gaze"), ML2REC_STREAM_RUNNING);
  fake_xr::gNoSampleTime = true;  // the tracker stops giving samples
  run(4000);
  EXPECT_EQ(state("eye_gaze"), ML2REC_STREAM_LOST);
  fake_xr::gNoSampleTime = false;
  run(100);
  EXPECT_EQ(state("eye_gaze"), ML2REC_STREAM_RUNNING);
  ASSERT_EQ(ml2rec_session_stop(s), ML2REC_OK);
  ml2rec_session_destroy(s);
  std::remove(path.c_str());
}

TEST(Session, WithoutEyeStreamsTheTrackerIsNotStarted) {
  ml2rec::ManualClock clock;
  PFN_xrWaitFrame waitFrame = fake_xr::install();
  fake_xr::setHandles(0x9);  // a new session: no tracker yet
  fake_xr::gEyeTrackersCreated = 0;
  const std::string path = tempPath("ml2rec_headonly");
  ml2rec_session* s = nullptr;
  ASSERT_EQ(ml2rec_session_create(&s), ML2REC_OK);
  ASSERT_EQ(ml2rec_session_enable_xr_streams(s, ML2REC_XR_HEAD_POSE), ML2REC_OK);
  ASSERT_EQ(ml2rec_session_start(s, path.c_str()), ML2REC_OK);
  clock.waitForSleepers(kThreads);
  for (int i = 0; i < 5; ++i) {
    unityFrame(s, waitFrame, clock);
  }
  clock.advanceMs(500);
  EXPECT_EQ(fake_xr::gEyeTrackersCreated, 0);
  ml2rec_stream_stats st{};
  ASSERT_EQ(ml2rec_session_get_stats(s, 0, &st), ML2REC_OK);
  EXPECT_GE(st.frames_written, 25u);
  ASSERT_EQ(ml2rec_session_stop(s), ML2REC_OK);
  ml2rec_session_destroy(s);
  std::remove(path.c_str());
}

// A gaze without a sample time is no sample: stamped with the time of the poll, the first real sample
// would seem to lie before it.
TEST(Session, WritesNoGazeWithoutASampleTime) {
  ml2rec::ManualClock clock;
  fake_xr::install();
  fake_xr::gNoSampleTime = true;
  const std::string path = tempPath("ml2rec_notime");
  ml2rec_session* s = nullptr;
  ASSERT_EQ(ml2rec_session_create(&s), ML2REC_OK);
  ASSERT_EQ(ml2rec_session_enable_xr_streams(s, ML2REC_XR_EYE_GAZE), ML2REC_OK);
  ASSERT_EQ(ml2rec_session_start(s, path.c_str()), ML2REC_OK);
  clock.waitForSleepers(kThreads);
  clock.advanceMs(500);
  ml2rec_stream_stats st{};
  ml2rec_session_get_stats(s, 0, &st);
  EXPECT_EQ(st.frames_in, 0u);
  fake_xr::gNoSampleTime = false;
  clock.advanceMs(500);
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
  for (auto& [id, times] : counts.dataTimes) {
    if (reader.getFlavor(id) != "magicleap2/eye_gaze") continue;
    EXPECT_GE(times.size(), 29u);
    for (size_t i = 1; i < times.size(); ++i) {
      EXPECT_NEAR(times[i] - times[i - 1], 1.0 / 60, 1e-5);
    }
  }
  std::remove(path.c_str());
}

// The display time predicted in a session that is gone means nothing in the next one.
TEST(Session, ForgetsTheDisplayTimeOfAnOldSession) {
  ml2rec::ManualClock clock;
  PFN_xrWaitFrame waitFrame = fake_xr::install();
  fake_xr::waitForFrame(waitFrame, ml2rec_clock_monotonic_ns());
  int64_t xr = -1, t = -1;
  EXPECT_EQ(ml2rec_xr_predicted_display_time(&xr, &t), ML2REC_OK);
  EXPECT_EQ(t, ml2rec_clock_monotonic_ns());
  fake_xr::setHandles(0x22);
  EXPECT_EQ(ml2rec_xr_predicted_display_time(&xr, &t), ML2REC_OK);
  EXPECT_EQ(xr, 0);
  EXPECT_EQ(t, 0);
}

// Unity's main thread starts the session and calls write_frame: a stalled runtime must not cost it a
// frame.
TEST(Session, MakesNoRuntimeCallOnTheAppsThread) {
  ml2rec::ManualClock clock;
  PFN_xrWaitFrame waitFrame = fake_xr::install();
  const std::string path = tempPath("ml2rec_mainthread");
  ml2rec_session* s = nullptr;
  ASSERT_EQ(ml2rec_session_create(&s), ML2REC_OK);
  ASSERT_EQ(ml2rec_session_enable_xr_streams(s, ML2REC_XR_EYE_GAZE | ML2REC_XR_GAZE_BEHAVIOR |
                                                    ML2REC_XR_HEAD_POSE | ML2REC_XR_TIME_PAIRS),
            ML2REC_OK);
  {
    fake_xr::ForbidCalls forbid;
    ASSERT_EQ(ml2rec_session_start(s, path.c_str()), ML2REC_OK);
    clock.waitForSleepers(kThreads);
    for (int i = 0; i < 100; ++i) {
      unityFrame(s, waitFrame, clock);
      int64_t xr = 0, t = 0;
      ASSERT_EQ(ml2rec_xr_predicted_display_time(&xr, &t), ML2REC_OK);
      EXPECT_EQ(xr - t, fake_xr::gXrOffsetNs);
    }
    EXPECT_EQ(fake_xr::gForbiddenCalls, 0);
  }
  ml2rec_stream_stats st{};
  for (int32_t i = 0; i < 3; ++i) {
    ml2rec_session_get_stats(s, i, &st);
    EXPECT_GT(st.frames_written, 80u) << i;
  }
  ASSERT_EQ(ml2rec_session_stop(s), ML2REC_OK);
  ml2rec_session_destroy(s);
  std::remove(path.c_str());
}

TEST(Session, ReleasesTheEyeTrackerWhenItStops) {
  ml2rec::ManualClock clock;
  fake_xr::install();
  const std::string path = tempPath("ml2rec_release");
  for (int i = 0; i < 2; ++i) {
    fake_xr::setHandles(0x2 + i * 0x10);
    fake_xr::gEyeTrackersCreated = fake_xr::gEyeTrackersDestroyed = 0;
    ml2rec_session* s = nullptr;
    ASSERT_EQ(ml2rec_session_create(&s), ML2REC_OK);
    ASSERT_EQ(ml2rec_session_enable_xr_streams(s, ML2REC_XR_EYE_GAZE), ML2REC_OK);
    ASSERT_EQ(ml2rec_session_start(s, path.c_str()), ML2REC_OK);
    clock.waitForSleepers(kThreads);
    clock.advanceMs(200);
    EXPECT_EQ(fake_xr::gEyeTrackersCreated, 1);
    EXPECT_EQ(fake_xr::gEyeTrackersDestroyed, 0);
    ASSERT_EQ(ml2rec_session_stop(s), ML2REC_OK);
    EXPECT_EQ(fake_xr::gEyeTrackersDestroyed, 1);
    ml2rec_session_destroy(s);
    std::remove(path.c_str());
  }
}

TEST(Session, CallsNothingInADestroyedInstance) {
  ml2rec::ManualClock clock;
  PFN_xrWaitFrame waitFrame = fake_xr::install();
  const std::string path = tempPath("ml2rec_instance");
  ml2rec_session* s = nullptr;
  ASSERT_EQ(ml2rec_session_create(&s), ML2REC_OK);
  ASSERT_EQ(ml2rec_session_enable_xr_streams(s, ML2REC_XR_EYE_GAZE | ML2REC_XR_HEAD_POSE |
                                                    ML2REC_XR_TIME_PAIRS),
            ML2REC_OK);
  ASSERT_EQ(ml2rec_session_start(s, path.c_str()), ML2REC_OK);
  clock.waitForSleepers(kThreads);
  auto run = [&] {
    for (int i = 0; i < 10; ++i) {
      unityFrame(s, waitFrame, clock);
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
  clock.advanceMs(200);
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

TEST(Session, ReportsAFileThatCannotBeWritten) {
  signal(SIGXFSZ, SIG_IGN);
  rlimit original{};
  getrlimit(RLIMIT_FSIZE, &original);
  rlimit small = original;
  small.rlim_cur = 1 << 20;
  ASSERT_EQ(setrlimit(RLIMIT_FSIZE, &small), 0);
  const std::string path = tempPath("ml2rec_full");
  ml2rec_session* s = nullptr;
  ASSERT_EQ(ml2rec_session_create(&s), ML2REC_OK);
  const int32_t id = addEncodedCv(s);
  ASSERT_EQ(ml2rec_session_start(s, path.c_str()), ML2REC_OK);
  ml2rec_frame_input in{};
  EXPECT_EQ(ml2rec_session_write_frame(s, &in), ML2REC_OK);
  int32_t status = ML2REC_OK;
  for (int i = 0; i < 80 && status == ML2REC_OK; ++i) {
    for (int n = 0; n < 10; ++n) writeEncoded(s, id, 16384);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    status = ml2rec_session_write_frame(s, &in);
  }
  EXPECT_EQ(status, ML2REC_ERR_IO);
  for (int32_t i = 0; i < ml2rec_session_stream_count(s); ++i) {
    ml2rec_stream_stats st{};
    ml2rec_session_get_stats(s, i, &st);
    EXPECT_EQ(st.state, ML2REC_STREAM_FAILED) << i;
  }
  EXPECT_EQ(ml2rec_session_stop(s), ML2REC_ERR_IO);
  ml2rec_session_destroy(s);
  setrlimit(RLIMIT_FSIZE, &original);
  std::remove(path.c_str());
}

TEST(Session, RejectsCodecsOtherThanH265) {
  ml2rec_session* s = nullptr;
  ASSERT_EQ(ml2rec_session_create(&s), ML2REC_OK);
  ml2rec_video_config vc{};
  vc.kind = ML2REC_VIDEO_RGB_CV;
  vc.source = ML2REC_SOURCE_CAMERA2;
  vc.width = 1440;
  vc.height = 1080;
  vc.fps = 30;
  int32_t id = -1;
  for (uint32_t codec : {0u, 2u, 3u}) {  // 2 was H.264
    vc.codec = codec;
    EXPECT_EQ(ml2rec_session_add_video(s, &vc, &id), ML2REC_ERR_INVALID_ARG) << codec;
  }
  vc.codec = ML2REC_CODEC_H265;
  EXPECT_EQ(ml2rec_session_add_video(s, &vc, &id), ML2REC_OK);
  ml2rec_session_destroy(s);
}

TEST(Session, RejectsAnUnknownVideoKind) {
  ml2rec_session* s = nullptr;
  ASSERT_EQ(ml2rec_session_create(&s), ML2REC_OK);
  ml2rec_video_config vc{};
  vc.source = ML2REC_SOURCE_CAMERA2;
  vc.codec = ML2REC_CODEC_H265;
  vc.width = 1440;
  vc.height = 1080;
  vc.fps = 30;
  int32_t id = -1;
  EXPECT_EQ(ml2rec_session_add_video(s, &vc, &id), ML2REC_ERR_INVALID_ARG);
  ml2rec_session_destroy(s);
}

TEST(Session, RejectsAnUnknownVideoSource) {
  ml2rec_session* s = nullptr;
  ASSERT_EQ(ml2rec_session_create(&s), ML2REC_OK);
  ml2rec_video_config vc{};
  vc.kind = ML2REC_VIDEO_RGB_CV;
  vc.source = 99;
  vc.codec = ML2REC_CODEC_H265;
  vc.width = 1440;
  vc.height = 1080;
  vc.fps = 30;
  int32_t id = -1;
  EXPECT_EQ(ml2rec_session_add_video(s, &vc, &id), ML2REC_ERR_INVALID_ARG);
  ml2rec_session_destroy(s);
}

TEST(Session, RejectsEncodedFramesForAStreamThatEncodes) {
  const std::string path = tempPath("ml2rec_source");
  ml2rec_session* s = nullptr;
  ASSERT_EQ(ml2rec_session_create(&s), ML2REC_OK);
  ml2rec_video_config vc{};
  vc.kind = ML2REC_VIDEO_RGB_CV;
  vc.source = ML2REC_SOURCE_CAMERA2;
  vc.codec = ML2REC_CODEC_H265;
  vc.width = 64;
  vc.height = 64;
  vc.fps = 30;
  int32_t id = -1;
  ASSERT_EQ(ml2rec_session_add_video(s, &vc, &id), ML2REC_OK);
  ml2rec_session_start(s, path.c_str());  // no camera on the host
  const std::vector<uint8_t> nal = fakeNal(32, 100);
  ml2rec_encoded_frame f{};
  f.capture_t_ns = ml2rec_clock_monotonic_ns();
  f.data = nal.data();
  f.size = static_cast<uint32_t>(nal.size());
  f.is_keyframe = 1;
  EXPECT_EQ(ml2rec_video_write_encoded(s, id, &f), ML2REC_ERR_INVALID_ARG);
  ml2rec_stream_stats st{};
  ASSERT_EQ(ml2rec_session_get_stats(s, id, &st), ML2REC_OK);
  EXPECT_EQ(st.frames_in, 0u);
  ml2rec_session_stop(s);
  ml2rec_session_destroy(s);
  std::remove(path.c_str());
}

TEST(Session, RejectsTwoStreamsWithOneLabel) {
  fake_xr::install();
  for (const char* label : {"rgb_cv", "unity_frame", "stats"}) {
    const std::string path = tempPath("ml2rec_label");
    ml2rec_session* s = nullptr;
    ASSERT_EQ(ml2rec_session_create(&s), ML2REC_OK);
    ml2rec_video_config vc{};
    vc.kind = ML2REC_VIDEO_RGB_CV;
    vc.source = ML2REC_SOURCE_ENCODED;
    vc.codec = ML2REC_CODEC_H265;
    vc.width = 64;
    vc.height = 64;
    vc.fps = 30;
    vc.label = "rgb_cv";
    int32_t id = -1;
    ASSERT_EQ(ml2rec_session_add_video(s, &vc, &id), ML2REC_OK);
    vc.kind = ML2REC_VIDEO_RGB_MR;
    vc.label = label;
    ASSERT_EQ(ml2rec_session_add_video(s, &vc, &id), ML2REC_OK);
    EXPECT_EQ(ml2rec_session_start(s, path.c_str()), ML2REC_ERR_INVALID_ARG);
    EXPECT_NE(std::string(ml2rec_last_error()).find(label), std::string::npos);
    EXPECT_NE(std::remove(path.c_str()), 0);
    EXPECT_EQ(ml2rec_session_start(s, path.c_str()), ML2REC_ERR_STATE);
    ml2rec_session_destroy(s);
  }
}

TEST(Session, AFailedStartLeavesRoomForAnother) {
  const std::string path = tempPath("ml2rec_room");
  for (const bool noFile : {false, true}) {
    ml2rec_session* failed = nullptr;
    ASSERT_EQ(ml2rec_session_create(&failed), ML2REC_OK);
    if (!noFile) {
      addEncodedCv(failed);
      addEncodedCv(failed);  // the same label again
    }
    EXPECT_EQ(ml2rec_session_start(failed, "/no/such/folder/a.vrs"),
              noFile ? ML2REC_ERR_IO : ML2REC_ERR_INVALID_ARG);
    ml2rec_session* s = nullptr;
    ASSERT_EQ(ml2rec_session_create(&s), ML2REC_OK);
    EXPECT_EQ(ml2rec_session_start(s, path.c_str()), ML2REC_OK);
    ml2rec_session_destroy(failed);  // while the other one records
    ml2rec_session* third = nullptr;
    ASSERT_EQ(ml2rec_session_create(&third), ML2REC_OK);
    EXPECT_EQ(ml2rec_session_start(third, path.c_str()), ML2REC_ERR_STATE);
    ml2rec_session_destroy(third);
    ml2rec_session_destroy(s);  // it stops first
  }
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

// On the real clock: what a frame's record says the call before it took, against the calls' durations.
TEST(Session, TimesTheWholeWriteFrameCall) {
  struct Frames : vrs::RecordFormatStreamPlayer {
    std::vector<float> ms;
    bool onDataLayoutRead(const vrs::CurrentRecord&, size_t, vrs::DataLayout& dl) override {
      auto* value = dl.findDataPieceValue<float>("last_native_write_frame_ms");
      if (value != nullptr) ms.push_back(value->get());
      return true;
    }
  } frames;
  const std::string path = ::testing::TempDir() + "ml2rec_frames" + std::to_string(getpid()) + ".vrs";
  ml2rec_session* s = nullptr;
  ASSERT_EQ(ml2rec_session_create(&s), ML2REC_OK);
  ASSERT_EQ(ml2rec_session_start(s, path.c_str()), ML2REC_OK);
  double callsMs = 0;
  for (int i = 0; i < 500; ++i) {
    const ml2rec_frame_input in{};
    const int64_t start = ml2rec_clock_monotonic_ns();
    ml2rec_session_write_frame(s, &in);
    if (i < 499) callsMs += static_cast<double>(ml2rec_clock_monotonic_ns() - start) * 1e-6;
  }
  EXPECT_EQ(ml2rec_session_stop(s), ML2REC_OK);
  ml2rec_session_destroy(s);
  vrs::RecordFileReader reader;
  ASSERT_EQ(reader.openFile(path), 0);
  for (auto id : reader.getStreams()) {
    if (reader.getTag(id, "label") == "unity_frame") reader.setStreamPlayer(id, &frames);
  }
  reader.readAllRecords();
  std::remove(path.c_str());
  ASSERT_EQ(frames.ms.size(), 500u);
  EXPECT_TRUE(std::isnan(frames.ms[0]));
  double recordedMs = 0;
  for (size_t i = 1; i < frames.ms.size(); ++i) recordedMs += frames.ms[i];
  EXPECT_LE(recordedMs, callsMs);
  EXPECT_GT(recordedMs, 0.42 * callsMs);
}

// The tracker's first samples are from before the recording: they cost the cheap call a poll, like one that
// was written.
TEST(Session, ReadsASampleFromBeforeTheStartOnce) {
  ml2rec::ManualClock clock;
  fake_xr::install();
  const std::string path = ::testing::TempDir() + "ml2rec_before" + std::to_string(getpid()) + ".vrs";
  ml2rec_session* s = nullptr;
  ASSERT_EQ(ml2rec_session_create(&s), ML2REC_OK);
  ASSERT_EQ(ml2rec_session_enable_xr_streams(s, ML2REC_XR_EYE_GAZE), ML2REC_OK);
  ASSERT_EQ(ml2rec_session_start(s, path.c_str()), ML2REC_OK);
  clock.waitForSleepers(kThreads);
  const auto callsIn40Ms = [&] {
    const int64_t before = fake_xr::gTrackerCalls;
    clock.advanceMs(40);
    return fake_xr::gTrackerCalls - before;
  };
  const int64_t first = callsIn40Ms();
  clock.advanceMs(1000);
  EXPECT_NEAR(static_cast<double>(first), static_cast<double>(callsIn40Ms()), 12);
  EXPECT_EQ(ml2rec_session_stop(s), ML2REC_OK);
  ml2rec_session_destroy(s);
  std::remove(path.c_str());
}
