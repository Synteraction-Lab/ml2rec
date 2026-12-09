// The app's live CV frames: the ring on its own, then in sessions with the fake camera and reader.
#include <gtest/gtest.h>

#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include <vrs/DataLayout.h>
#include <vrs/DataPieces.h>
#include <vrs/RecordFileReader.h>
#include <vrs/RecordFormatStreamPlayer.h>

#include "camera_rig.h"
#include "fake_video.h"
#include "live_frames.h"
#include "manual_clock.h"
#include "ml2rec/ml2rec.h"
#include "test_config.h"

namespace {

using ml2rec::LiveFrameRing;

constexpr uint32_t kW = 8, kH = 4;

// An NV12 image whose bytes are all `value`.
struct Image {
  explicit Image(int64_t rawNs, uint8_t value, uint32_t w = kW, uint32_t h = kH)
      : pixels(w * h * 3 / 2, value) {
    frame.raw_capture_time_ns = rawNs;
    frame.plane_data[0] = pixels.data();
    frame.plane_data[1] = pixels.data() + w * h;
    frame.plane_data[2] = pixels.data() + w * h + 1;
    frame.plane_row_stride[0] = frame.plane_row_stride[1] = frame.plane_row_stride[2] = w;
    frame.plane_pixel_stride[0] = 1;
    frame.plane_pixel_stride[1] = frame.plane_pixel_stride[2] = 2;
    frame.plane_data_length[0] = w * h;
    frame.plane_data_length[1] = w * h / 2;
    frame.plane_data_length[2] = w * h / 2 - 1;
    frame.width = w;
    frame.height = h;
    frame.pixel_format = ML2REC_PIXEL_NV12;
  }
  std::vector<uint8_t> pixels;
  ml2rec_image_frame frame{};
};

LiveFrameRing::Result result(int64_t rawNs) {
  LiveFrameRing::Result r;
  r.meta.rawTimeNs = rawNs;
  r.meta.captureTNs = rawNs - 1000;
  r.meta.frameNumber = static_cast<uint64_t>(rawNs);
  return r;
}

// Publishes what is paired, as the result thread does once it has looked up the poses.
int publishPairs(LiveFrameRing& ring) {
  size_t slot = 0;
  LiveFrameRing::Result r;
  int n = 0;
  for (; ring.takePair(&slot, &r); ++n) ring.publishPair(slot, ml2rec::liveFrameMeta(r.meta));
  return n;
}

void offerImage(LiveFrameRing& ring, const ml2rec_image_frame& image, int64_t arrivalTNs) {
  ring.offerImage(image, arrivalTNs);
  publishPairs(ring);
}

void addResult(LiveFrameRing& ring, int64_t rawNs) {
  ring.addResult(result(rawNs));
  publishPairs(ring);
}

// Offers a frame's image and its result.
void offer(LiveFrameRing& ring, int64_t rawNs, uint8_t value) {
  offerImage(ring, Image(rawNs, value).frame, rawNs);
  addResult(ring, rawNs);
}

bool allBytes(const ml2rec_live_frame& f, uint8_t value) {
  for (size_t i = 0; i < f.width * f.height * 3 / 2; ++i) {
    if (f.data[i] != value) return false;
  }
  return true;
}

}  // namespace

TEST(LiveFrameRing, PublishesAFrameOnceItHasPixelsAndResult) {
  LiveFrameRing ring(kW, kH, 1);
  ml2rec_live_frame f{};
  EXPECT_EQ(ring.acquire(&f), ML2REC_ERR_STATE);
  offerImage(ring, Image(100, 7).frame, 5);
  EXPECT_EQ(ring.acquire(&f), ML2REC_ERR_STATE);  // no time yet
  addResult(ring, 100);
  ASSERT_EQ(ring.acquire(&f), ML2REC_OK);
  EXPECT_EQ(f.raw_capture_time_ns, 100);
  EXPECT_EQ(f.t_ns, 100 - 1000);
  EXPECT_EQ(f.arrival_t_ns, 5);
  EXPECT_EQ(f.width, kW);
  EXPECT_EQ(f.height, kH);
  EXPECT_TRUE(allBytes(f, 7));
  EXPECT_EQ(ring.release(f.lease), ML2REC_OK);

  // The result first.
  addResult(ring, 200);
  EXPECT_EQ(ring.acquire(&f), ML2REC_OK);
  EXPECT_EQ(f.raw_capture_time_ns, 100);
  EXPECT_EQ(ring.release(f.lease), ML2REC_OK);
  offerImage(ring, Image(200, 9).frame, 6);
  ASSERT_EQ(ring.acquire(&f), ML2REC_OK);
  EXPECT_EQ(f.raw_capture_time_ns, 200);
  EXPECT_TRUE(allBytes(f, 9));
  EXPECT_EQ(ring.release(f.lease), ML2REC_OK);
  EXPECT_EQ(ring.stats().frames_published, 2u);
}

TEST(LiveFrameRing, KeepsAHeldFrameAsItWas) {
  LiveFrameRing ring(kW, kH, 1);
  offer(ring, 100, 1);
  ml2rec_live_frame held{}, newest{};
  ASSERT_EQ(ring.acquire(&held), ML2REC_OK);
  for (int i = 1; i <= 20; ++i) {
    offer(ring, 100 + i, static_cast<uint8_t>(1 + i));
  }
  EXPECT_TRUE(allBytes(held, 1));
  ASSERT_EQ(ring.acquire(&newest), ML2REC_OK);
  EXPECT_EQ(newest.raw_capture_time_ns, 120);
  EXPECT_TRUE(allBytes(newest, 21));
  EXPECT_EQ(ring.stats().frames_skipped, 0u);
  EXPECT_EQ(ring.release(held.lease), ML2REC_OK);
  EXPECT_EQ(ring.release(newest.lease), ML2REC_OK);
}

TEST(LiveFrameRing, SkipsTheFramesThatFindEverySlotHeld) {
  LiveFrameRing ring(kW, kH, 1);
  std::vector<ml2rec_live_frame> held;
  for (int i = 0; i < static_cast<int>(LiveFrameRing::kSlots); ++i) {
    offer(ring, 100 + i, static_cast<uint8_t>(i));
    held.emplace_back();
    ASSERT_EQ(ring.acquire(&held.back()), ML2REC_OK);
  }
  offer(ring, 200, 50);
  offer(ring, 201, 51);
  EXPECT_EQ(ring.stats().frames_skipped, 2u);
  for (size_t i = 0; i < held.size(); ++i) {
    EXPECT_TRUE(allBytes(held[i], static_cast<uint8_t>(i))) << i;
  }
  ml2rec_live_frame f{};
  ASSERT_EQ(ring.acquire(&f), ML2REC_OK);
  EXPECT_EQ(f.raw_capture_time_ns, 103);  // the newest that found room
  EXPECT_EQ(ring.release(f.lease), ML2REC_OK);

  EXPECT_EQ(ring.release(held[0].lease), ML2REC_OK);
  offer(ring, 202, 52);
  ASSERT_EQ(ring.acquire(&f), ML2REC_OK);
  EXPECT_EQ(f.raw_capture_time_ns, 202);
  EXPECT_TRUE(allBytes(f, 52));
}

TEST(LiveFrameRing, DropsAFrameWhoseResultNeverCame) {
  LiveFrameRing ring(kW, kH, 1);
  offerImage(ring, Image(100, 1).frame, 0);  // its result is lost
  offer(ring, 101, 2);
  addResult(ring, 100);  // too late: a newer frame is out
  ml2rec_live_frame f{};
  ASSERT_EQ(ring.acquire(&f), ML2REC_OK);
  EXPECT_EQ(f.raw_capture_time_ns, 101);
  EXPECT_EQ(ring.stats().frames_unmatched, 1u);
  EXPECT_EQ(ring.stats().frames_published, 1u);
  // Images without results take no slot from the newer frames.
  for (int i = 0; i < 10; ++i) {
    offerImage(ring, Image(200 + i, 3).frame, 0);
  }
  offer(ring, 300, 4);
  EXPECT_EQ(ring.release(f.lease), ML2REC_OK);
  ASSERT_EQ(ring.acquire(&f), ML2REC_OK);
  EXPECT_EQ(f.raw_capture_time_ns, 300);
}

TEST(LiveFrameRing, CopiesEveryNthFrame) {
  LiveFrameRing ring(kW, kH, 3);
  for (int i = 0; i < 9; ++i) {
    offer(ring, 100 + i, static_cast<uint8_t>(i));
  }
  const ml2rec_live_frame_stats s = ring.stats();
  EXPECT_EQ(s.frames_in, 9u);
  EXPECT_EQ(s.frames_published, 3u);
  ml2rec_live_frame f{};
  ASSERT_EQ(ring.acquire(&f), ML2REC_OK);
  EXPECT_EQ(f.raw_capture_time_ns, 106);
}

// A frame that is not copied is never paired, so its poses are not looked up.
TEST(LiveFrameRing, PairsOnlyTheFramesItCopies) {
  LiveFrameRing ring(kW, kH, 3);
  int pairs = 0;
  for (int i = 0; i < 9; ++i) {
    ring.addResult(result(100 + i));  // the result first, as usual
    ring.offerImage(Image(100 + i, 1).frame, 0);
    pairs += publishPairs(ring);
  }
  EXPECT_EQ(pairs, 3);
  EXPECT_EQ(ring.stats().frames_published, 3u);
}

TEST(LiveFrameRing, IgnoresAnImageOfAnotherSize) {
  LiveFrameRing ring(kW, kH, 1);
  offerImage(ring, Image(100, 1, kW * 2, kH).frame, 0);
  addResult(ring, 100);
  ml2rec_live_frame f{};
  EXPECT_EQ(ring.acquire(&f), ML2REC_ERR_STATE);
  const ml2rec_live_frame_stats s = ring.stats();
  EXPECT_EQ(s.frames_in, 1u);
  EXPECT_EQ(s.frames_invalid, 1u);
  EXPECT_EQ(s.frames_skipped, 0u);
}

TEST(LiveFrameRing, CountsTruncatedPlaneAsInvalidWithoutAffectingSkipped) {
  LiveFrameRing ring(kW, kH, 1);
  Image bad(100, 1);
  bad.frame.plane_data_length[1] = 1;
  offerImage(ring, bad.frame, 0);
  addResult(ring, 100);
  ml2rec_live_frame f{};
  EXPECT_EQ(ring.acquire(&f), ML2REC_ERR_STATE);
  const ml2rec_live_frame_stats s = ring.stats();
  EXPECT_EQ(s.frames_in, 1u);
  EXPECT_EQ(s.frames_invalid, 1u);
  EXPECT_EQ(s.frames_skipped, 0u);
  EXPECT_EQ(s.frames_published, 0u);
}

TEST(LiveFrameRing, RefusesALeaseThatIsNotHeld) {
  LiveFrameRing ring(kW, kH, 1);
  offer(ring, 100, 1);
  ml2rec_live_frame f{};
  ASSERT_EQ(ring.acquire(&f), ML2REC_OK);
  EXPECT_EQ(ring.release(f.lease + LiveFrameRing::kSlots), ML2REC_ERR_INVALID_ARG);
  EXPECT_EQ(ring.release(f.lease), ML2REC_OK);
  EXPECT_EQ(ring.release(f.lease), ML2REC_ERR_INVALID_ARG);
}

// A copy of a lease released twice must not release another holder's lease of the same frame.
TEST(LiveFrameRing, GivesEachLeaseItsOwnId) {
  LiveFrameRing ring(kW, kH, 1);
  offer(ring, 100, 1);
  ml2rec_live_frame a{}, b{};
  ASSERT_EQ(ring.acquire(&a), ML2REC_OK);
  ASSERT_EQ(ring.acquire(&b), ML2REC_OK);
  EXPECT_EQ(a.raw_capture_time_ns, b.raw_capture_time_ns);
  EXPECT_NE(a.lease, b.lease);
  EXPECT_EQ(ring.release(a.lease), ML2REC_OK);
  EXPECT_EQ(ring.release(a.lease), ML2REC_ERR_INVALID_ARG);
  EXPECT_EQ(ring.release(b.lease), ML2REC_OK);
}

TEST(LiveFrameRing, RefusesMoreLeasesOfAFrameThanItKeeps) {
  LiveFrameRing ring(kW, kH, 1);
  offer(ring, 100, 1);
  ml2rec_live_frame f{};
  for (size_t i = 0; i < LiveFrameRing::kLeasesPerSlot; ++i) ASSERT_EQ(ring.acquire(&f), ML2REC_OK);
  EXPECT_EQ(ring.acquire(&f), ML2REC_ERR_STATE);
  EXPECT_EQ(ring.release(f.lease), ML2REC_OK);
  EXPECT_EQ(ring.acquire(&f), ML2REC_OK);
}

TEST(LiveFrameMeta, PutsTheCameraInTheAppSpace) {
  ml2rec::FrameMeta m;
  m.poseValid = true;
  const float s = std::sqrt(0.5f);
  m.position = {1, 2, 3};
  m.orientation = {0, 0, 0, 1};
  m.headInMlworld = {{0, 0, 0}, {0, s, 0, s}};  // a quarter turn about y
  m.headInWorld = {{10, 0, 0}, {0, 0, 0, 1}};
  const ml2rec_live_frame f = ml2rec::liveFrameMeta(m);
  // T_world_camera = T_world_head * inverse(T_mlworld_head) * T_mlworld_camera.
  EXPECT_NEAR(f.t_world_camera_txyz_m[0], 10 - 3, 1e-5);
  EXPECT_NEAR(f.t_world_camera_txyz_m[1], 2, 1e-5);
  EXPECT_NEAR(f.t_world_camera_txyz_m[2], 1, 1e-5);
  EXPECT_NEAR(f.t_world_camera_qxyzw[1], -s, 1e-5);
  EXPECT_NEAR(f.t_world_camera_qxyzw[3], s, 1e-5);

  m.poseValid = false;
  const ml2rec_live_frame unknown = ml2rec::liveFrameMeta(m);
  EXPECT_EQ(unknown.pose_valid, 0u);
  EXPECT_TRUE(std::isnan(unknown.t_mlworld_camera_txyz_m[0]));
  EXPECT_TRUE(std::isnan(unknown.t_world_camera_qxyzw[3]));
}

namespace {

constexpr int kHousekeeping = 1;
constexpr int kPerVideo = 2;  // its camera and its drain thread

class LiveFrames : public ::testing::Test {
 protected:
  void create(int liveInterval, bool mixedReality = false) {
    path_ = ::testing::TempDir() + "ml2rec_live" + std::to_string(getpid()) + ".vrs";
    ASSERT_EQ(ml2rec_session_create(&s_), ML2REC_OK);
    test_config::Config config;
    config.video(test_config::kCv, "camera2", 64, 32, 30, "0", liveInterval);
    if (mixedReality) config.video(test_config::kMr, "camera2", 64, 32, 30);
    status_ = config.apply(s_);
  }
  void start() {
    ASSERT_EQ(status_, ML2REC_OK);
    ASSERT_EQ(ml2rec_session_start(s_, path_.c_str()), ML2REC_OK);
    clock_.waitForSleepers(kHousekeeping + kPerVideo);
  }
  // Frames reach the ring through threads that the test's clock does not drive.
  bool acquireNewerThan(int64_t rawNs, ml2rec_live_frame* out) {
    for (int i = 0; i < 2000; ++i) {
      if (ml2rec_session_acquire_live_frame(s_, out) == ML2REC_OK) {
        if (out->raw_capture_time_ns > rawNs) return true;
        EXPECT_EQ(ml2rec_session_release_live_frame(s_, out->lease), ML2REC_OK);
      }
      if (i % 20 == 19) clock_.advanceMs(5);
      std::this_thread::sleep_for(std::chrono::microseconds(500));
    }
    return false;
  }
  void stop() {
    std::atomic<bool> done{false};
    std::thread stopper([&] {
      EXPECT_EQ(ml2rec_session_stop(s_), ML2REC_OK);
      done = true;
    });
    while (!done) {
      clock_.advanceMs(1);
      std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
    stopper.join();
  }
  ml2rec_stream_stats cvStats() {
    ml2rec_stream_stats st{};
    EXPECT_EQ(ml2rec_session_get_stats(s_, 0, &st), ML2REC_OK);
    return st;
  }
  ml2rec_live_frame_stats liveStats() {
    ml2rec_live_frame_stats st{};
    EXPECT_EQ(ml2rec_session_live_frame_stats(s_, &st), ML2REC_OK);
    return st;
  }
  // The recorded CV frames' capture time by raw capture time, after destroy().
  std::map<int64_t, int64_t> recordedTimes() {
    struct Times : vrs::RecordFormatStreamPlayer {
      std::map<int64_t, int64_t> byRaw;
      bool onDataLayoutRead(const vrs::CurrentRecord& r, size_t, vrs::DataLayout& dl) override {
        if (r.recordType == vrs::Record::Type::DATA) {
          byRaw[dl.findDataPieceValue<int64_t>("raw_capture_timestamp_ns")->get()] =
              dl.findDataPieceValue<int64_t>("capture_timestamp_ns")->get();
        }
        return true;
      }
    } times;
    vrs::RecordFileReader reader;
    EXPECT_EQ(reader.openFile(path_), 0);
    for (auto id : reader.getStreams()) {
      if (reader.getTag(id, "label") == "rgb_cv") reader.setStreamPlayer(id, &times);
    }
    reader.readAllRecords();
    return times.byRaw;
  }
  void destroy() {
    ml2rec_session_destroy(s_);
    s_ = nullptr;
  }
  void TearDown() override {
    if (s_ != nullptr) destroy();
    std::remove(path_.c_str());
    EXPECT_EQ(fake_video::violations(), 0);
  }

  ml2rec::ManualClock clock_;
  std::string path_;
  ml2rec_session* s_ = nullptr;
  int32_t status_ = ML2REC_OK;
};

bool hasEvent(const std::string& what) {
  for (const std::string& e : fake_video::events()) {
    if (e == what) return true;
  }
  return false;
}

}  // namespace

TEST_F(LiveFrames, GiveTheNewestFrameWithTheTimeAndPoseItIsRecordedWith) {
  fake_video::Install fakes;
  create(1);
  start();
  ml2rec_live_frame f{};
  ASSERT_TRUE(acquireNewerThan(0, &f));
  EXPECT_EQ(f.width, 64u);
  EXPECT_EQ(f.height, 32u);
  EXPECT_EQ(fake_video::imageTimestamp(f.data), f.raw_capture_time_ns);  // its own pixels
  EXPECT_EQ(f.capture_time_source, 0u);  // the fake camera's results leave it to the caller
  EXPECT_NE(f.capture_ml_time_ns, 0);
  ASSERT_EQ(f.pose_valid, 1u);
  const ml2rec::Pose camera = fake_video::cameraPose(f.capture_ml_time_ns);
  EXPECT_EQ(f.t_mlworld_camera_txyz_m[0], camera.position.x);
  EXPECT_EQ(f.t_mlworld_camera_qxyzw[3], camera.orientation.w);
  EXPECT_FALSE(std::isnan(f.t_mlworld_head_qxyzw[3]));
  clock_.advanceMs(500);
  stop();
  ml2rec_live_frame late{};
  EXPECT_EQ(ml2rec_session_acquire_live_frame(s_, &late), ML2REC_ERR_STATE);
  // The lease outlives the stop, until it is released.
  EXPECT_EQ(fake_video::imageTimestamp(f.data), f.raw_capture_time_ns);
  EXPECT_EQ(ml2rec_session_release_live_frame(s_, f.lease), ML2REC_OK);
  EXPECT_GT(liveStats().frames_published, 5u);
  destroy();
  const std::map<int64_t, int64_t> recorded = recordedTimes();
  ASSERT_EQ(recorded.count(f.raw_capture_time_ns), 1u);
  EXPECT_EQ(recorded.at(f.raw_capture_time_ns), f.t_ns);
}

TEST_F(LiveFrames, WaitForTheResultOfAnImageThatCameFirst) {
  fake_video::Options options;
  options.readerImagesFirst = true;
  fake_video::Install fakes(options);
  create(1);
  start();
  ml2rec_live_frame f{};
  ASSERT_TRUE(acquireNewerThan(0, &f));
  EXPECT_EQ(fake_video::imageTimestamp(f.data), f.raw_capture_time_ns);
  EXPECT_EQ(ml2rec_session_release_live_frame(s_, f.lease), ML2REC_OK);
  stop();
}

TEST_F(LiveFrames, OpenNoReaderUnlessAskedFor) {
  fake_video::Install fakes;
  create(0);
  start();
  clock_.advanceMs(500);
  ml2rec_live_frame f{};
  EXPECT_EQ(ml2rec_session_acquire_live_frame(s_, &f), ML2REC_ERR_UNSUPPORTED);
  ml2rec_live_frame_stats st{};
  EXPECT_EQ(ml2rec_session_live_frame_stats(s_, &st), ML2REC_ERR_UNSUPPORTED);
  EXPECT_EQ(ml2rec_session_release_live_frame(s_, 0), ML2REC_ERR_UNSUPPORTED);
  stop();
  EXPECT_FALSE(hasEvent("rgb_cv reader opening"));
  EXPECT_EQ(fake_video::readerImages(), 0);
}

TEST_F(LiveFrames, CloseTheReaderFirst) {
  fake_video::Install fakes;
  create(1);
  start();
  clock_.advanceMs(200);
  stop();
  const std::vector<std::string> e = fake_video::events();
  const auto at = [&](const std::string& what) { return std::find(e.begin(), e.end(), what) - e.begin(); };
  EXPECT_LT(at("rgb_cv camera opened"), at("rgb_cv reader opening"));
  EXPECT_LT(at("rgb_cv reader closed"), at("rgb_cv camera closing"));
}

TEST_F(LiveFrames, AStopWaitsForTheReaderOnlySoLong) {
  fake_video::Options options;
  options.readerCloseNs = 8000000000;
  options.framesAfterEndDropped = true;  // the camera streams until the reader has closed
  fake_video::Install fakes(options);
  create(1);
  start();
  clock_.advanceMs(200);
  std::atomic<bool> done{false};
  std::thread stopper([&] {
    EXPECT_EQ(ml2rec_session_stop(s_), ML2REC_OK);
    done = true;
  });
  int ms = 0;
  for (; !done; ++ms) {
    clock_.advanceMs(1);
    std::this_thread::sleep_for(std::chrono::microseconds(200));
  }
  stopper.join();
  EXPECT_LE(ms, 2500);
  destroy();
  // Then it closes, the camera after it.
  ml2rec::StopEvent never;
  std::atomic<bool> reaped{false};
  std::thread waiter([&] {
    ml2rec::waitForClosingCameras(never);
    reaped = true;
  });
  for (int i = 0; i < 4000 && !reaped; ++i) {
    clock_.advanceMs(5);
    std::this_thread::sleep_for(std::chrono::microseconds(200));
  }
  EXPECT_TRUE(hasEvent("rgb_cv camera closed"));
  EXPECT_TRUE(reaped);
  waiter.join();
}

TEST_F(LiveFrames, HeldFramesCostTheAppNotTheRecording) {
  fake_video::Install fakes;
  create(1);
  start();
  std::vector<ml2rec_live_frame> held;
  int64_t newest = 0;
  while (held.size() < ml2rec::LiveFrameRing::kSlots) {
    held.emplace_back();
    ASSERT_TRUE(acquireNewerThan(newest, &held.back()));
    newest = held.back().raw_capture_time_ns;
  }
  const uint64_t writtenBefore = cvStats().frames_written;
  clock_.advanceMs(1000);
  stop();
  const ml2rec_stream_stats cv = cvStats();
  EXPECT_GE(cv.frames_written - writtenBefore, 28u);
  EXPECT_LE(cv.frames_dropped, 1u);
  EXPECT_EQ(cv.frames_in, cv.frames_written + cv.frames_dropped);
  EXPECT_GE(liveStats().frames_skipped, 25u);
  for (const ml2rec_live_frame& f : held) {
    EXPECT_EQ(fake_video::imageTimestamp(f.data), f.raw_capture_time_ns);
    EXPECT_EQ(ml2rec_session_release_live_frame(s_, f.lease), ML2REC_OK);
  }
}

TEST_F(LiveFrames, CopyEveryNthFrame) {
  fake_video::Install fakes;
  create(3);
  start();
  clock_.advanceMs(1000);
  stop();
  const ml2rec_live_frame_stats st = liveStats();
  EXPECT_GE(st.frames_in, 27u);
  EXPECT_LE(st.frames_published, (st.frames_in + 2) / 3);
  EXPECT_GE(st.frames_published + st.frames_unmatched, st.frames_in / 3);
  // The recording looks up every frame's poses once; live frames only those they copy.
  const ml2rec_stream_stats cv = cvStats();
  EXPECT_LE(static_cast<uint64_t>(fake_video::poseLookups()), cv.frames_in + (st.frames_in + 2) / 3 + 2);
}

TEST_F(LiveFrames, LeaveTheRecordingAloneWhenTheReaderDoesNotOpen) {
  fake_video::Options options;
  options.readerOpenFails = true;
  fake_video::Install fakes(options);
  create(1);
  start();
  clock_.advanceMs(1000);
  ml2rec_live_frame f{};
  EXPECT_EQ(ml2rec_session_acquire_live_frame(s_, &f), ML2REC_ERR_STATE);
  EXPECT_EQ(liveStats().reader_failed, 1u);
  stop();
  EXPECT_GE(cvStats().frames_written, 28u);
  EXPECT_EQ(cvStats().state, static_cast<uint32_t>(ML2REC_STREAM_IDLE));
}

// The last frame of a reader that broke is not handed out as the newest.
TEST_F(LiveFrames, SayWhenTheReaderBreaks) {
  fake_video::Options options;
  options.readerFailsAfter = 10;
  fake_video::Install fakes(options);
  create(1);
  start();
  ml2rec_live_frame f{};
  for (int i = 0; i < 200 && fake_video::readerImages() < 10; ++i) {
    clock_.advanceMs(10);
    std::this_thread::sleep_for(std::chrono::microseconds(500));
  }
  ASSERT_EQ(fake_video::readerImages(), 10);
  clock_.advanceMs(200);
  EXPECT_EQ(liveStats().reader_failed, 1u);
  EXPECT_EQ(ml2rec_session_acquire_live_frame(s_, &f), ML2REC_ERR_STATE);
  stop();
}

TEST_F(LiveFrames, ReopenFailedReaderOnResumeWithoutInterruptingCvCamera) {
  fake_video::Options options;
  options.readerFailsAfter = 10;
  fake_video::Install fakes(options);
  create(1);
  start();
  for (int i = 0; i < 200 && fake_video::readerImages() < 10; ++i) {
    clock_.advanceMs(10);
    std::this_thread::sleep_for(std::chrono::microseconds(500));
  }
  ASSERT_EQ(fake_video::readerImages(), 10);
  clock_.advanceMs(200);
  ASSERT_EQ(liveStats().reader_failed, 1u);
  ASSERT_EQ(cvStats().state, static_cast<uint32_t>(ML2REC_STREAM_RUNNING));
  const uint64_t publishedBefore = liveStats().frames_published;

  ASSERT_EQ(ml2rec_session_pause(s_), ML2REC_OK);
  clock_.advanceMs(100);
  int64_t asleep = 0;
  ASSERT_EQ(ml2rec_session_resume(s_, &asleep), ML2REC_OK);
  for (int i = 0; i < 200 && liveStats().frames_published <= publishedBefore; ++i) {
    clock_.advanceMs(10);
    std::this_thread::sleep_for(std::chrono::microseconds(500));
  }
  EXPECT_EQ(liveStats().reader_failed, 0u);
  EXPECT_GT(liveStats().frames_published, publishedBefore);
  ml2rec_live_frame f{};
  ASSERT_EQ(ml2rec_session_acquire_live_frame(s_, &f), ML2REC_OK);
  EXPECT_EQ(ml2rec_session_release_live_frame(s_, f.lease), ML2REC_OK);
  // CV camera itself was never closed during resume.
  const std::vector<std::string> ev = fake_video::events();
  EXPECT_EQ(std::count(ev.begin(), ev.end(), "rgb_cv camera closed"), 0);
  stop();
}

TEST_F(LiveFrames, AreRefusedBesideMixedReality) {
  create(1, true);
  EXPECT_EQ(status_, ML2REC_ERR_INVALID_ARG);
  EXPECT_EQ(std::string(ml2rec_last_error()),
            "session_configure: streams.rgb_cv.live_frame_interval_frames: not while rgb_mr is "
            "recorded: live frames are read from the main camera, which the mixed reality camera "
            "shuts down");
  // And may be configured again.
  test_config::Config config;
  config.video(test_config::kCv, "camera2", 64, 32, 30, "0", 1);
  EXPECT_EQ(config.apply(s_), ML2REC_OK);
  EXPECT_EQ(ml2rec_session_stream_count(s_), 6);
}

TEST_F(LiveFrames, ComeOnlyFromTheCamera) {
  ASSERT_EQ(ml2rec_session_create(&s_), ML2REC_OK);
  test_config::Config config;
  config.video(test_config::kCv, "buffer", 64, 32, 30, "0", 1);
  EXPECT_EQ(config.apply(s_), ML2REC_ERR_INVALID_ARG);
}

TEST_F(LiveFrames, CanBeTakenOnAnyThreadWhileRecording) {
  fake_video::Install fakes;
  create(1);
  start();
  std::atomic<bool> done{false};
  std::atomic<int> taken{0};
  std::thread app([&] {
    while (!done) {
      ml2rec_live_frame f{};
      if (ml2rec_session_acquire_live_frame(s_, &f) == ML2REC_OK) {
        if (fake_video::imageTimestamp(f.data) == f.raw_capture_time_ns) ++taken;
        EXPECT_EQ(ml2rec_session_release_live_frame(s_, f.lease), ML2REC_OK);
      }
      std::this_thread::yield();
    }
  });
  for (int i = 0; i < 50; ++i) {
    clock_.advanceMs(20);
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  stop();
  done = true;
  app.join();
  EXPECT_GT(taken, 0);
}
