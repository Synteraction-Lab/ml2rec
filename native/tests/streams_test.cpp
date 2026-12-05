#include "streams.h"

#include <gtest/gtest.h>

#include <atomic>
#include <thread>

namespace ml2rec {

TEST(TimeSyncStream, WritesOnlyPairsThatAreLaterThanTheLast) {
  TimeSyncStream stream("TEST");
  WriterBacklog backlog({}, 0, [] { return 0; });
  stream.setBacklog(&backlog);
  stream.start();
  const StreamCounters& c = stream.counters();
  stream.write(1000, 1);
  stream.write(1000, 2);
  stream.write(999, 3);
  EXPECT_EQ(c.framesIn.load(), 1u);
  EXPECT_EQ(c.framesWritten.load(), 1u);
  stream.write(1001, 4);
  EXPECT_EQ(c.framesWritten.load(), 2u);
}

// The health check runs at the moment of a stream's first sample, many times over.
TEST(StreamBase, ASampleDuringTheHealthCheckIsNotLost) {
  constexpr int kRounds = 10000;
  constexpr int64_t kLaterNs = 10000000000LL;
  std::atomic<StreamBase*> stream{nullptr};
  std::atomic<int> started{0}, checked{0};
  std::thread health([&] {
    for (int i = 1; i <= kRounds; ++i) {
      while (started != i) {
      }
      for (volatile int wait = 0; wait < i % 40; wait = wait + 1) {
      }
      stream.load()->updateHealth(kLaterNs);
      checked = i;
    }
  });
  int lost = 0;
  for (int i = 1; i <= kRounds; ++i) {
    TimeSyncStream sample("TEST");
    WriterBacklog backlog({}, 0, [] { return 0; });
    sample.setBacklog(&backlog);
    sample.start();
    stream = &sample;
    started = i;
    sample.write(1000, 1);
    while (checked != i) {
    }
    lost += sample.counters().state == ML2REC_STREAM_LOST;
  }
  health.join();
  EXPECT_EQ(lost, 0);
}

TEST(StreamBase, StatsAndTimePairsAreNeverLate) {
  StatsStream stats;
  XrTimeStream xrTime;
  SystemTimeStream boottime("BOOTTIME", monotonicNs);
  UnityTimeStream unityTime;
  EXPECT_EQ(stats.firstSampleTimeoutNs(), 0);
  EXPECT_EQ(xrTime.firstSampleTimeoutNs(), 0);
  EXPECT_EQ(boottime.firstSampleTimeoutNs(), 0);
  EXPECT_EQ(unityTime.firstSampleTimeoutNs(), 0);
}

}  // namespace ml2rec
