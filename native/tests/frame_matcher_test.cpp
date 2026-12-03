#include <gtest/gtest.h>

#include <chrono>
#include <thread>

#include "frame_matcher.h"

using ml2rec::FrameMatcher;
using ml2rec::FrameMeta;
using ml2rec::StreamCounters;
using std::chrono::milliseconds;

namespace {

constexpr milliseconds kNoWait{0};

FrameMeta meta(int64_t t) {
  FrameMeta m;
  m.captureTNs = t;
  return m;
}

// What the pipeline does with a frame that take() found.
void write(StreamCounters& c) { c.framesWritten++; }

void expectCounts(const StreamCounters& c, uint64_t in, uint64_t written, uint64_t dropped) {
  EXPECT_EQ(c.framesIn.load(), in);
  EXPECT_EQ(c.framesWritten.load(), written);
  EXPECT_EQ(c.framesDropped.load(), dropped);
  EXPECT_EQ(in, written + dropped);
}

}  // namespace

TEST(FrameMatcher, PairsFramesByTime) {
  StreamCounters c;
  FrameMatcher m(c);
  for (int64_t t : {10, 20, 30}) m.captured(t, meta(t * 1000));
  FrameMeta out;
  for (int64_t t : {10, 20, 30}) {
    ASSERT_TRUE(m.take(t, &out, kNoWait));
    EXPECT_EQ(out.captureTNs, t * 1000);
    write(c);
  }
  m.finish();
  expectCounts(c, 3, 3, 0);
}

TEST(FrameMatcher, CountsAFrameWhoseMetadataNeverArrives) {
  StreamCounters c;
  FrameMatcher m(c);
  m.captured(10, meta(1));
  FrameMeta out;
  ASSERT_TRUE(m.take(10, &out, kNoWait));
  write(c);
  EXPECT_FALSE(m.take(20, &out, kNoWait));  // the last frame, after the camera closed
  m.finish();
  expectCounts(c, 2, 1, 1);
}

TEST(FrameMatcher, CountsAFrameOnceWhenItsMetadataIsTooLate) {
  StreamCounters c;
  FrameMatcher m(c);
  FrameMeta out;
  EXPECT_FALSE(m.take(10, &out, kNoWait));
  m.captured(10, meta(1));
  m.captured(20, meta(2));
  ASSERT_TRUE(m.take(20, &out, kNoWait));
  write(c);
  m.finish();
  expectCounts(c, 2, 1, 1);
}

TEST(FrameMatcher, CountsFramesTheEncoderSkipped) {
  StreamCounters c;
  FrameMatcher m(c);
  for (int64_t t : {10, 20, 30}) m.captured(t, meta(t));
  FrameMeta out;
  ASSERT_TRUE(m.take(30, &out, kNoWait));
  write(c);
  m.finish();
  expectCounts(c, 3, 1, 2);
}

TEST(FrameMatcher, CountsFramesStillWaitingAtTheEnd) {
  StreamCounters c;
  FrameMatcher m(c);
  for (int64_t t : {10, 20, 30}) m.captured(t, meta(t));
  FrameMeta out;
  ASSERT_TRUE(m.take(10, &out, kNoWait));
  write(c);
  m.finish();
  m.finish();
  expectCounts(c, 3, 1, 2);
}

TEST(FrameMatcher, CountsLostFrames) {
  StreamCounters c;
  FrameMatcher m(c);
  m.lost();
  m.finish();
  expectCounts(c, 1, 0, 1);
}

TEST(FrameMatcher, DropsTheOldestWhenTheEncoderStalls) {
  StreamCounters c;
  FrameMatcher m(c);
  for (int64_t t = 0; t < 300; ++t) m.captured(t, meta(t));
  m.finish();
  expectCounts(c, 300, 0, 300);
}

TEST(FrameMatcher, WaitsForMetadata) {
  StreamCounters c;
  FrameMatcher m(c);
  std::thread camera([&] {
    std::this_thread::sleep_for(milliseconds(20));
    m.captured(10, meta(5));
  });
  FrameMeta out;
  EXPECT_TRUE(m.take(10, &out, milliseconds(2000)));
  EXPECT_EQ(out.captureTNs, 5);
  write(c);
  camera.join();
  m.finish();
  expectCounts(c, 1, 1, 0);
}

TEST(FrameMatcher, AddLeavesCountingToTheCaller) {
  StreamCounters c;
  FrameMatcher m(c);
  c.framesIn++;
  m.add(10, meta(1));
  FrameMeta out;
  ASSERT_TRUE(m.take(10, &out, kNoWait));
  write(c);
  m.finish();
  expectCounts(c, 1, 1, 0);
}

TEST(FixedQueue, KeepsOrderWhileItWrapsAndDropsTheOldest) {
  ml2rec::FixedQueue<int, 3> q;
  EXPECT_TRUE(q.empty());
  for (int i = 0; i < 3; ++i) EXPECT_FALSE(q.push(i));
  EXPECT_TRUE(q.push(3));  // 0 goes
  EXPECT_EQ(q.size(), 3u);
  EXPECT_EQ(q.front(), 1);
  EXPECT_FALSE(q.remove(0));
  EXPECT_TRUE(q.remove(2));
  EXPECT_FALSE(q.push(4));
  for (int expected : {1, 3, 4}) {
    ASSERT_FALSE(q.empty());
    EXPECT_EQ(q.front(), expected);
    q.pop();
  }
  EXPECT_TRUE(q.empty());
}

TEST(FrameMatcher, CountsTheFramesThatDoNotFit) {
  StreamCounters c;
  FrameMatcher m(c);
  for (int64_t t = 0; t < 300; ++t) m.captured(t, meta(t + 1));
  EXPECT_EQ(c.framesDropped.load(), 300u - 256u);
  m.finish();
  expectCounts(c, 300, 0, 300);
}

TEST(FrameMatcher, CountsAFrameOnceWhoseMetadataWasPushedOut) {
  StreamCounters c;
  FrameMatcher m(c);
  for (int64_t t = 0; t < 257; ++t) m.captured(t, meta(t + 1));
  FrameMeta out;
  EXPECT_FALSE(m.take(0, &out, milliseconds(2000)));  // and without waiting for it
  for (int64_t t = 1; t < 257; ++t) {
    ASSERT_TRUE(m.take(t, &out, kNoWait));
    write(c);
  }
  m.finish();
  expectCounts(c, 257, 256, 1);
}

TEST(FrameMatcher, CountsAFrameOnceWhoseMetadataComesLaterThanItsHistory) {
  StreamCounters c;
  FrameMatcher m(c);
  FrameMeta out;
  for (int64_t t = 1; t <= 65; ++t) EXPECT_FALSE(m.take(t, &out, kNoWait));
  m.captured(1, meta(1));
  m.captured(65, meta(65));
  m.finish();
  expectCounts(c, 65, 0, 65);
}

TEST(FrameMatcher, FailsFastWhenLaterMetadataIsQueued) {
  StreamCounters c;
  FrameMatcher m(c);
  m.captured(20, meta(200));
  FrameMeta out;
  const auto start = std::chrono::steady_clock::now();
  EXPECT_FALSE(m.take(10, &out, milliseconds(2000)));
  EXPECT_LT(std::chrono::steady_clock::now() - start, milliseconds(200));
  m.captured(10, meta(100));  // late metadata is not counted again
  ASSERT_TRUE(m.take(20, &out, kNoWait));
  EXPECT_EQ(out.captureTNs, 200);
  write(c);
  m.finish();
  expectCounts(c, 2, 1, 1);
}

TEST(FrameMatcher, FailsFastWhenLaterMetadataArrivesWhileWaiting) {
  StreamCounters c;
  FrameMatcher m(c);
  std::thread camera([&] {
    std::this_thread::sleep_for(milliseconds(20));
    m.captured(20, meta(200));
  });
  FrameMeta out;
  const auto start = std::chrono::steady_clock::now();
  EXPECT_FALSE(m.take(10, &out, milliseconds(2000)));
  EXPECT_LT(std::chrono::steady_clock::now() - start, milliseconds(500));
  camera.join();
  ASSERT_TRUE(m.take(20, &out, kNoWait));
  EXPECT_EQ(out.captureTNs, 200);
  write(c);
  m.finish();
  expectCounts(c, 2, 1, 1);
}
