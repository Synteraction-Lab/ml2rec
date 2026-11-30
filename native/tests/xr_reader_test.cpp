#include "xr_reader.h"

#include <gtest/gtest.h>

#include "fake_openxr.h"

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

}  // namespace
}  // namespace ml2rec
