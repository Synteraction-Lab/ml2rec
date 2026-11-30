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

  ml2rec_xr_handles handles{0x1, 0x33, 0x3, 0};
  ml2rec_xr_set_handles(&handles);
  EXPECT_EQ(xr.latestGazeXrTime(before, now), 0);
  EXPECT_FALSE(xr.readEye(before, now, &eye));
  EXPECT_FALSE(xr.readGazeBehavior(before, &behavior));
  EXPECT_FALSE(xr.readHead(before, now, &head));

  const uint64_t after = xr.generation();
  EXPECT_NE(after, before);
  EXPECT_TRUE(xr.readEye(after, now, &eye));
  EXPECT_TRUE(xr.readHead(after, now, &head));
}

TEST(XrReader, AnotherAppSpaceIsNotAnotherSession) {
  fake_xr::install();
  const uint64_t before = XrReader::get().generation();
  ml2rec_xr_handles handles{0x1, 0x2, 0x44, 0};
  ml2rec_xr_set_handles(&handles);
  EXPECT_EQ(XrReader::get().generation(), before);
}

}  // namespace
}  // namespace ml2rec
