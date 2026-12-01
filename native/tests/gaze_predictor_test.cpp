#include "gaze_predictor.h"

#include <gtest/gtest.h>

#include <unistd.h>

#include <string>
#include <vector>

#include <vrs/RecordFileReader.h>

#include "fake_openxr.h"
#include "manual_clock.h"
#include "ml2rec/ml2rec.h"

namespace ml2rec {
namespace {

constexpr int64_t kMs = 1000000;

TEST(GazePredictor, PollsUntilItHasSeenEnough) {
  GazePredictor p;
  for (int i = 0; i < 7; ++i) {
    const int64_t t = i * GazePredictor::kPeriodNs;
    p.seen(t, t + 15 * kMs);
    EXPECT_EQ(p.nextPoll(t + 15 * kMs), t + 17 * kMs);
  }
}

TEST(GazePredictor, SleepsUntilJustBeforeTheNextSample) {
  GazePredictor p;
  int64_t t = 0;
  for (int i = 0; i < 20; ++i) {
    t = i * GazePredictor::kPeriodNs;
    p.seen(t, t + (14 + i % 3) * kMs);
  }
  // The shortest lag seen is 14 ms, less 1 ms to be on time.
  EXPECT_EQ(p.nextPoll(t + 15 * kMs), t + GazePredictor::kPeriodNs + 13 * kMs);
  // Due, but not there yet: it polls.
  const int64_t due = t + GazePredictor::kPeriodNs + 13 * kMs;
  EXPECT_EQ(p.nextPoll(due), due + 2 * kMs);
}

TEST(GazePredictor, PollsForASecondAfterAMissedSample) {
  GazePredictor p;
  int64_t t = 0;
  for (int i = 0; i < 20; ++i) {
    t = i * GazePredictor::kPeriodNs;
    p.seen(t, t + 14 * kMs);
  }
  t += 2 * GazePredictor::kPeriodNs;
  p.seen(t, t + 14 * kMs);
  EXPECT_EQ(p.nextPoll(t + 14 * kMs), t + 16 * kMs);
  for (int i = 1; i <= 59; ++i) {
    p.seen(t + i * GazePredictor::kPeriodNs, t + i * GazePredictor::kPeriodNs + 14 * kMs);
  }
  const int64_t last = t + 59 * GazePredictor::kPeriodNs;
  EXPECT_EQ(p.nextPoll(last + 14 * kMs), last + 16 * kMs);
  const int64_t after = last + GazePredictor::kPeriodNs;
  p.seen(after, after + 14 * kMs);
  EXPECT_EQ(p.nextPoll(after + 14 * kMs), after + GazePredictor::kPeriodNs + 13 * kMs);
}

struct Result {
  int eye = 0, behavior = 0, wakeups = 0;
  double largestGapMs = 0;
};

// A minute of both eye streams.
Result record(uint32_t flags, int64_t jitterNs, int64_t behaviorExtraNs, int64_t behaviorLateNs = 0) {
  ManualClock clock;
  fake_xr::install();
  fake_xr::gTrackerJitterNs = jitterNs;
  fake_xr::gBehaviorExtraNs = behaviorExtraNs;
  fake_xr::gBehaviorLateNs = behaviorLateNs;
  const std::string path = ::testing::TempDir() + "ml2rec_predict" + std::to_string(getpid()) + ".vrs";
  ml2rec_session* s = nullptr;
  EXPECT_EQ(ml2rec_session_create(&s), ML2REC_OK);
  ml2rec_session_enable_xr_streams(s, ML2REC_XR_EYE_GAZE | ML2REC_XR_GAZE_BEHAVIOR | flags);
  EXPECT_EQ(ml2rec_session_start(s, path.c_str()), ML2REC_OK);
  clock.waitForSleepers(2);
  const int before = fake_xr::gTimespecToTimeCalls;
  clock.advanceMs(60000);
  Result r;
  r.wakeups = fake_xr::gTimespecToTimeCalls - before;
  EXPECT_EQ(ml2rec_session_stop(s), ML2REC_OK);
  ml2rec_session_destroy(s);
  fake_xr::gTrackerJitterNs = 0;
  fake_xr::gBehaviorExtraNs = 0;
  fake_xr::gBehaviorLateNs = 0;
  vrs::RecordFileReader reader;
  EXPECT_EQ(reader.openFile(path), 0);
  for (const char* flavor : {"magicleap2/eye_gaze", "magicleap2/gaze_behavior"}) {
    double last = 0;
    for (const auto& record : reader.getIndex()) {
      if (record.recordType != vrs::Record::Type::DATA ||
          reader.getFlavor(record.streamId) != flavor) {
        continue;
      }
      if (last > 0) r.largestGapMs = std::max(r.largestGapMs, (record.timestamp - last) * 1e3);
      last = record.timestamp;
      ++(std::string(flavor) == "magicleap2/eye_gaze" ? r.eye : r.behavior);
    }
  }
  std::remove(path.c_str());
  return r;
}

// It is replaced by the next one a few milliseconds after it appeared, while the gaze is on time.
TEST(GazePrediction, ReadsABehaviorThatComesLate) {
  for (int64_t lateMs : {5, 9, 12}) {
    EXPECT_NEAR(record(0, 0, 0, lateMs * kMs).behavior, 3597, 2) << lateMs;
    EXPECT_NEAR(record(ML2REC_XR_PREDICT_GAZE, 0, 0, lateMs * kMs).behavior, 3597, 2) << lateMs;
  }
}

TEST(GazePrediction, LosesNoSampleAndWakesLessOften) {
  for (int64_t jitterMs : {0, 3, 6, 10}) {
    for (int64_t extraMs : {0, 3, 8}) {
      const Result polled = record(0, jitterMs * kMs, extraMs * kMs);
      const Result predicted = record(ML2REC_XR_PREDICT_GAZE, jitterMs * kMs, extraMs * kMs);
      EXPECT_NEAR(polled.eye, 3597, 2);
      EXPECT_NEAR(polled.behavior, 3597, 3);
      EXPECT_NEAR(predicted.eye, polled.eye, 1) << jitterMs << " " << extraMs;
      EXPECT_NEAR(predicted.behavior, polled.behavior, 1) << jitterMs << " " << extraMs;
      EXPECT_LT(predicted.largestGapMs, 17) << jitterMs << " " << extraMs;
      EXPECT_LT(predicted.wakeups, polled.wakeups * 2 / 3) << jitterMs << " " << extraMs;
    }
  }
}

}  // namespace
}  // namespace ml2rec
