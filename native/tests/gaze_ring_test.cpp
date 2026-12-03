#include "gaze_ring.h"

#include <cmath>
#include <cstring>
#include <thread>

#include "xr_recording.h"

namespace {

using ml2rec::GazeRing;

constexpr int64_t kMs = 1000000;

ml2rec_gaze_sample sample(int64_t tNs, float x, uint32_t flags = 3) {
  ml2rec_gaze_sample s{};
  s.t_ns = tNs;
  s.origin_in_head_m[0] = x;
  s.direction_in_head[0] = std::sin(x);
  s.direction_in_head[2] = -std::cos(x);
  s.openness[1] = x;
  s.flags = flags;
  s.confidence = 2;
  return s;
}

TEST(GazeRing, GivesTheLatest) {
  GazeRing ring;
  ml2rec_gaze_sample out;
  EXPECT_FALSE(ring.latest(&out));
  for (int i = 0; i < 300; ++i) ring.add(sample(i, 0));
  ASSERT_TRUE(ring.latest(&out));
  EXPECT_EQ(out.t_ns, 299);
  ring.clear();
  EXPECT_FALSE(ring.latest(&out));
}

TEST(GazeRing, InterpolatesBetweenTheSamplesAround) {
  GazeRing ring;
  for (int i = 0; i < 300; ++i) ring.add(sample(i * 16 * kMs, 0.01f * static_cast<float>(i)));
  ml2rec_gaze_sample out;
  ASSERT_TRUE(ring.at(290 * 16 * kMs, &out));
  EXPECT_FLOAT_EQ(out.origin_in_head_m[0], 2.9f);
  ASSERT_TRUE(ring.at(290 * 16 * kMs + 4 * kMs, &out));
  EXPECT_EQ(out.t_ns, 290 * 16 * kMs + 4 * kMs);
  EXPECT_NEAR(out.origin_in_head_m[0], 2.9025f, 1e-5);
  EXPECT_NEAR(out.openness[1], 2.9025f, 1e-5);
  EXPECT_NEAR(out.direction_in_head[0], std::sin(2.9025f), 1e-4);
  EXPECT_NEAR(std::hypot(out.direction_in_head[0], out.direction_in_head[2]), 1, 1e-6);
  EXPECT_FALSE(ring.at(299 * 16 * kMs + 1, &out)) << "the future";
  ASSERT_TRUE(ring.at((300 - 128) * 16 * kMs, &out)) << "the oldest";
  EXPECT_FALSE(ring.at((300 - 128) * 16 * kMs - 1, &out)) << "older than all";
}

TEST(GazeRing, BridgesNoGapAndNothingInvalid) {
  GazeRing ring;
  ml2rec_gaze_sample out;
  ring.add(sample(0, 0));
  ring.add(sample(50 * kMs, 1));
  ring.add(sample(101 * kMs, 2));
  ring.add(sample(117 * kMs, 3, ML2REC_GAZE_VALID));
  ring.add(sample(125 * kMs, 3));
  ring.add(sample(133 * kMs, 4, 0));
  EXPECT_TRUE(ring.at(25 * kMs, &out));
  EXPECT_FALSE(ring.at(75 * kMs, &out)) << "51 ms apart";
  ASSERT_TRUE(ring.at(110 * kMs, &out));
  EXPECT_EQ(out.flags, static_cast<uint32_t>(ML2REC_GAZE_VALID)) << "valid in the world only if both are";
  ASSERT_TRUE(ring.at(121 * kMs, &out));
  EXPECT_EQ(out.flags, static_cast<uint32_t>(ML2REC_GAZE_VALID));
  EXPECT_FALSE(ring.at(129 * kMs, &out));
  EXPECT_FALSE(ring.at(133 * kMs, &out));
}

// Nothing is between: the sample is the answer, whatever comes after it.
// The world rays of two samples on either side of a change of `world` are in different spaces.
TEST(GazeRing, MixesNoWorldRaysAcrossAChangeOfWorld) {
  GazeRing ring;
  ml2rec_gaze_sample a = sample(0, 0), b = sample(16 * kMs, 1);
  a.origin_in_world_m[0] = 1;
  b.origin_in_world_m[0] = 5;
  ring.add(a, 1);
  ring.add(b, 2);
  ml2rec_gaze_sample out;
  ASSERT_TRUE(ring.at(8 * kMs, &out));
  EXPECT_FLOAT_EQ(out.origin_in_head_m[0], 0.5f);
  EXPECT_EQ(out.flags & ML2REC_GAZE_IN_WORLD_VALID, 0u);
  EXPECT_EQ(out.origin_in_world_m[0], 0.0f);
  ring.add(sample(32 * kMs, 2), 2);
  ASSERT_TRUE(ring.at(24 * kMs, &out));
  EXPECT_NE(out.flags & ML2REC_GAZE_IN_WORLD_VALID, 0u);
}

TEST(GazeRing, GivesASampleAtItsOwnTime) {
  GazeRing ring;
  ml2rec_gaze_sample out;
  ring.add(sample(0, 0));
  ring.add(sample(16 * kMs, 1));
  ring.add(sample(32 * kMs, 2, 0));
  ring.add(sample(48 * kMs, 3));
  ring.add(sample(200 * kMs, 4));
  ASSERT_TRUE(ring.at(16 * kMs, &out)) << "the next is invalid";
  EXPECT_EQ(out.t_ns, 16 * kMs);
  EXPECT_FLOAT_EQ(out.origin_in_head_m[0], 1);
  ASSERT_TRUE(ring.at(48 * kMs, &out)) << "the next is after a gap";
  EXPECT_FLOAT_EQ(out.origin_in_head_m[0], 3);
  ASSERT_TRUE(ring.at(0, &out)) << "the oldest";
  EXPECT_FLOAT_EQ(out.origin_in_head_m[0], 0);
  EXPECT_FALSE(ring.at(32 * kMs, &out)) << "invalid itself";
}

// An openness or pupil that is not valid stays so between samples.
TEST(GazeRing, BlendsNoNaNIntoAValue) {
  GazeRing ring;
  ml2rec_gaze_sample a = sample(0, 0), b = sample(16 * kMs, 1);
  a.openness[0] = std::nanf("");
  b.pupil_diameter[1] = std::nanf("");
  ring.add(a);
  ring.add(b);
  ml2rec_gaze_sample out;
  for (const int64_t t : {int64_t{1}, 8 * kMs, 16 * kMs - 1}) {
    ASSERT_TRUE(ring.at(t, &out)) << t;
    EXPECT_TRUE(std::isnan(out.openness[0])) << t;
    EXPECT_TRUE(std::isnan(out.pupil_diameter[1])) << t;
    EXPECT_FALSE(std::isnan(out.openness[1])) << t;
    EXPECT_FALSE(std::isnan(out.origin_in_head_m[0])) << t;
  }
}

class LiveGaze : public XrRecording {
 protected:
  void TearDown() override {
    fake_xr::gEyeDataInvalid = false;
    XrRecording::TearDown();
  }
};

TEST_F(LiveGaze, IsWhatIsRecorded) {
  struct Gaze : vrs::RecordFormatStreamPlayer {
    std::vector<int64_t> times;
    vrs::Point3Df direction;
    bool onDataLayoutRead(const vrs::CurrentRecord& r, size_t, vrs::DataLayout& dl) override {
      if (r.recordType == vrs::Record::Type::DATA) {
        times.push_back(dl.findDataPieceValue<int64_t>("tracker_timestamp_ns")->get());
        direction = dl.findDataPieceValue<vrs::Point3Df>("gaze_direction_in_head")->get();
      }
      return true;
    }
  };
  create(test_config::Config().xr(test_config::kEyeGaze));
  ml2rec_gaze_sample live{}, between{};
  EXPECT_EQ(ml2rec_session_latest_gaze(s_, &live), ML2REC_ERR_STATE);
  ASSERT_EQ(ml2rec_session_start(s_, path_.c_str()), ML2REC_OK);
  clock_.waitForSleepers(2);
  EXPECT_EQ(ml2rec_session_latest_gaze(s_, &live), ML2REC_ERR_STATE) << "none yet";
  clock_.advanceMs(1000);
  ASSERT_EQ(ml2rec_session_latest_gaze(s_, &live), ML2REC_OK);
  EXPECT_EQ(live.flags, static_cast<uint32_t>(ML2REC_GAZE_VALID | ML2REC_GAZE_IN_WORLD_VALID));
  EXPECT_EQ(live.confidence, 2u);
  EXPECT_FLOAT_EQ(live.openness[0], 0.9f);
  EXPECT_FLOAT_EQ(live.pupil_diameter[1], 0.004f);
  EXPECT_EQ(ml2rec_session_gaze_at(s_, live.t_ns - 8 * kMs, &between), ML2REC_OK);
  stop();
  const Gaze g = read<Gaze>("eye_gaze");
  EXPECT_EQ(g.times.back(), live.t_ns);
  EXPECT_EQ(g.direction.x(), live.direction_in_head[0]);
  EXPECT_EQ(g.direction.z(), live.direction_in_head[2]);
}

// Not 0, which would pass for closed eyes and a pupil of no size.
TEST_F(LiveGaze, GivesNaNForAnOpennessOrPupilThatIsNotValid) {
  start(test_config::kEyeGaze);
  fake_xr::gEyeDataInvalid = true;
  clock_.advanceMs(500);
  ml2rec_gaze_sample live{}, between{};
  ASSERT_EQ(ml2rec_session_latest_gaze(s_, &live), ML2REC_OK);
  EXPECT_EQ(live.flags & ML2REC_GAZE_VALID, static_cast<uint32_t>(ML2REC_GAZE_VALID));
  ASSERT_EQ(ml2rec_session_gaze_at(s_, live.t_ns - 8 * kMs, &between), ML2REC_OK);
  for (const ml2rec_gaze_sample& g : {live, between}) {
    for (int i = 0; i < 2; ++i) {
      EXPECT_TRUE(std::isnan(g.openness[i])) << i;
      EXPECT_TRUE(std::isnan(g.pupil_diameter[i])) << i;
    }
  }
}

TEST_F(LiveGaze, NeedsTheGaze) {
  create(test_config::Config());
  ASSERT_EQ(ml2rec_session_start(s_, path_.c_str()), ML2REC_OK);
  ml2rec_gaze_sample live{};
  EXPECT_EQ(ml2rec_session_latest_gaze(s_, &live), ML2REC_ERR_UNSUPPORTED);
  EXPECT_EQ(ml2rec_session_gaze_at(s_, 1, &live), ML2REC_ERR_UNSUPPORTED);
}

}  // namespace
