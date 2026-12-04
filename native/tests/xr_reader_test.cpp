#include "xr_reader.h"

#include <gtest/gtest.h>

#include "fake_openxr.h"
#include "manual_clock.h"

namespace ml2rec {
namespace {

TEST(XrReader, ReadsNothingForASessionThatIsGone) {
  fake_xr::install();
  XrReader& xr = XrReader::get();
  const uint64_t before = xr.generation();
  const int64_t now = xr.monotonicNsToXrTime(ml2rec_clock_monotonic_ns());
  XrEyeSample eye;
  XrGazeBehaviorSample behavior;
  XrHeadSample head;
  EXPECT_NE(xr.latestGazeXrTime(before, now), 0);
  EXPECT_TRUE(xr.readEye(before, now, &eye));
  EXPECT_TRUE(xr.readGazeBehavior(before, &behavior));
  EXPECT_TRUE(xr.readHead(before, now, &head));

  fake_xr::setHandles(0x33);
  EXPECT_EQ(xr.latestGazeXrTime(before, now), 0);
  EXPECT_FALSE(xr.readEye(before, now, &eye));
  EXPECT_FALSE(xr.readGazeBehavior(before, &behavior));
  EXPECT_FALSE(xr.readHead(before, now, &head));

  const uint64_t after = xr.generation();
  EXPECT_NE(after, before);
  EXPECT_TRUE(xr.readEye(after, now, &eye));
  EXPECT_TRUE(xr.readHead(after, now, &head));
}

TEST(XrReader, TakesTheWorldGazeOnlyOfTheSameSample) {
  fake_xr::install();
  XrReader& xr = XrReader::get();
  const uint64_t generation = xr.generation();
  const int64_t now = xr.monotonicNsToXrTime(ml2rec_clock_monotonic_ns());
  XrEyeSample eye;
  ASSERT_TRUE(xr.readEye(generation, now, &eye));
  EXPECT_TRUE(eye.worldValid);
  fake_xr::gSampleArrivesBetweenCalls = true;
  ASSERT_TRUE(xr.readEye(generation, now, &eye));
  fake_xr::gSampleArrivesBetweenCalls = false;
  EXPECT_TRUE(eye.gaze.valid);
  EXPECT_FALSE(eye.worldValid);
}

TEST(XrReader, AnotherAppSpaceIsNotAnotherSession) {
  fake_xr::install();
  const uint64_t before = XrReader::get().generation();
  fake_xr::setHandles(0x2, 0x44);
  EXPECT_EQ(XrReader::get().generation(), before);
}

TEST(XrReader, SkipsTimeConversionsForRepeatedGazeBehavior) {
  ManualClock clock;
  fake_xr::install();
  // Step into the start of a 60 Hz tracker period so a +2 ms repeat stays on the same sample.
  clock.advanceMs(2);
  XrReader& xr = XrReader::get();
  const uint64_t gen = xr.generation();
  XrGazeBehaviorSample first;
  fake_xr::gTimeToTimespecCalls = 0;
  ASSERT_TRUE(xr.readGazeBehavior(gen, &first, 0));
  EXPECT_GT(first.tNs, 0);
  EXPECT_EQ(fake_xr::gTimeToTimespecCalls.load(), 2);

  // Same tracker sample on a 2 ms repeat poll skips both conversions.
  clock.advanceMs(2);
  XrGazeBehaviorSample repeated;
  ASSERT_TRUE(xr.readGazeBehavior(gen, &repeated, first.xrTime));
  EXPECT_EQ(repeated.tNs, 0);
  EXPECT_EQ(fake_xr::gTimeToTimespecCalls.load(), 2);

  // Next tracker sample converts both time and onsetTime again.
  clock.advanceMs(20);
  XrGazeBehaviorSample next;
  ASSERT_TRUE(xr.readGazeBehavior(gen, &next, first.xrTime));
  EXPECT_GT(next.tNs, first.tNs);
  EXPECT_EQ(fake_xr::gTimeToTimespecCalls.load(), 4);
}

TEST(XrReader, RefreshesCachedOffsetOnReverseConversion) {
  struct RestoreOffset {
    ~RestoreOffset() { fake_xr::gXrOffsetNs = fake_xr::kXrOffsetNs; }
  } restore;
  fake_xr::install();
  XrReader& xr = XrReader::get();
  const int64_t t0 = ml2rec_clock_monotonic_ns();
  EXPECT_EQ(xr.cachedMonotonicNs(t0 + fake_xr::kXrOffsetNs), t0);

  // Simulate an OpenXR clock offset step (e.g., after suspend) and verify reverse conversion updates cache.
  const int64_t shiftedOffset = fake_xr::kXrOffsetNs + 12345000000LL;
  fake_xr::gXrOffsetNs = shiftedOffset;
  EXPECT_EQ(xr.xrTimeToMonotonicNs(t0 + shiftedOffset), t0);
  EXPECT_EQ(xr.cachedMonotonicNs(t0 + shiftedOffset), t0);
}

}  // namespace
}  // namespace ml2rec
