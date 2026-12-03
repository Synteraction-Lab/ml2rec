// Every sample the eye tracker gives is recorded, whatever is recorded with it.
#include <gtest/gtest.h>

#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <string>

#include <vrs/RecordFileReader.h>

#include "fake_openxr.h"
#include "manual_clock.h"
#include "ml2rec/ml2rec.h"
#include "test_config.h"

namespace ml2rec {
namespace {

constexpr int64_t kMs = 1000000;

struct Result {
  int eye = 0, behavior = 0;
  double largestGapMs = 0;
};

// Twenty seconds.
Result record(uint32_t flags, int64_t jitterNs, int64_t behaviorExtraNs, int64_t behaviorLateNs = 0) {
  ManualClock clock;
  fake_xr::install();
  fake_xr::gTrackerJitterNs = jitterNs;
  fake_xr::gBehaviorExtraNs = behaviorExtraNs;
  fake_xr::gBehaviorLateNs = behaviorLateNs;
  const std::string path = ::testing::TempDir() + "ml2rec_eye" + std::to_string(getpid()) + ".vrs";
  ml2rec_session* s = nullptr;
  EXPECT_EQ(ml2rec_session_create(&s), ML2REC_OK);
  EXPECT_EQ(test_config::Config().xr(flags).apply(s), ML2REC_OK);
  EXPECT_EQ(ml2rec_session_start(s, path.c_str()), ML2REC_OK);
  clock.waitForSleepers(2);
  clock.advanceMs(20000);
  Result r;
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

constexpr uint32_t kGaze = test_config::kEyeGaze;
constexpr uint32_t kBehavior = test_config::kGazeBehavior;

TEST(EyeSampling, LosesNoSample) {
  for (const uint32_t flags : {kGaze, kBehavior, kGaze | kBehavior}) {
    for (const int64_t jitterMs : {0, 6, 10}) {
      for (const int64_t extraMs : {0, 8}) {
        const Result r = record(flags, jitterMs * kMs, extraMs * kMs);
        EXPECT_NEAR(r.eye, (flags & kGaze) ? 1197 : 0, 2) << flags << " " << jitterMs << " " << extraMs;
        EXPECT_NEAR(r.behavior, (flags & kBehavior) ? 1197 : 0, 3) << flags << " " << jitterMs << " " << extraMs;
        EXPECT_LT(r.largestGapMs, 17) << flags << " " << jitterMs << " " << extraMs;
      }
    }
  }
}

// It is replaced by the next one a few milliseconds after it appeared, while the gaze is on time.
TEST(EyeSampling, ReadsABehaviorThatComesLate) {
  for (const uint32_t flags : {kBehavior, kGaze | kBehavior}) {
    for (const int64_t lateMs : {5, 12}) {
      EXPECT_NEAR(record(flags, 0, 0, lateMs * kMs).behavior, 1197, 2) << flags << " " << lateMs;
    }
  }
}

TEST(EyeSampling, DeduplicatesGazeBehaviorBeforeTimeConversionAndRetriesFailure) {
  ManualClock clock;
  fake_xr::install();
  const std::string path =
      ::testing::TempDir() + "ml2rec_eye_dedup" + std::to_string(getpid()) + ".vrs";
  ml2rec_session* s = nullptr;
  ASSERT_EQ(ml2rec_session_create(&s), ML2REC_OK);
  ASSERT_EQ(test_config::Config().xr(kBehavior).apply(s), ML2REC_OK);
  ASSERT_EQ(ml2rec_session_start(s, path.c_str()), ML2REC_OK);
  clock.waitForSleepers(2);
  // Advance past initial pre-start latency, fail one poll's conversion, then run 1 s.
  clock.advanceMs(100);
  fake_xr::gTimeToTimespecFails = true;
  clock.advanceMs(2);
  fake_xr::gTimeToTimespecFails = false;
  fake_xr::gTimeToTimespecCalls = 0;
  clock.advanceMs(1000);
  const int calls = fake_xr::gTimeToTimespecCalls.load();
  ASSERT_EQ(ml2rec_session_stop(s), ML2REC_OK);
  ml2rec_session_destroy(s);
  vrs::RecordFileReader reader;
  ASSERT_EQ(reader.openFile(path), 0);
  int behavior = 0;
  for (const auto& rec : reader.getIndex()) {
    if (rec.recordType == vrs::Record::Type::DATA &&
        reader.getFlavor(rec.streamId) == "magicleap2/gaze_behavior") {
      ++behavior;
    }
  }
  std::remove(path.c_str());
  // ~60 unique samples over 1 s (~2 conversions each) rather than ~500 polls * 2 = 1000.
  EXPECT_LT(calls, 160);
  EXPECT_GE(behavior, 58);
}

}  // namespace
}  // namespace ml2rec
