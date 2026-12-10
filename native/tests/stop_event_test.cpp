// The real StopEvent, which the test core replaces: only this file's program has it.
#include "stop_event.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdio>
#include <fstream>
#include <string>
#include <thread>

#include "clock.h"
#include "disk_sync.h"

namespace ml2rec {
namespace {

TEST(StopEvent, WaitsForTheTimeGiven) {
  StopEvent event;
  const int64_t start = monotonicNs();
  EXPECT_FALSE(event.waitForNs(20000000));
  EXPECT_GE(monotonicNs() - start, 20000000);
}

TEST(StopEvent, WakesOnceItIsSet) {
  StopEvent event;
  std::thread setter([&] { event.set(); });
  EXPECT_TRUE(event.waitForNs(60000000000LL));
  setter.join();
  EXPECT_TRUE(event.waitForNs(60000000000LL));
}

TEST(StopEvent, WaitsUntilAnAbsoluteDeadline) {
  StopEvent event;
  const int64_t deadline = monotonicNs() + 20000000;
  EXPECT_FALSE(event.waitUntilNs(deadline));
  EXPECT_GE(monotonicNs(), deadline);
}

TEST(StopEvent, ReturnsAtOnceForADeadlineThatHasPassed) {
  StopEvent event;
  const int64_t start = monotonicNs();
  EXPECT_FALSE(event.waitUntilNs(start - 1000000));
  EXPECT_FALSE(event.waitUntilNs(0));
  EXPECT_FALSE(event.waitUntilNs(-1));
  EXPECT_LT(monotonicNs() - start, 1000000000);
}

TEST(StopEvent, WaitUntilReturnsAtOnceOnceSet) {
  StopEvent event;
  event.set();
  const int64_t start = monotonicNs();
  EXPECT_TRUE(event.waitUntilNs(start + 60000000000LL));
  EXPECT_TRUE(event.waitUntilNs(0));
  EXPECT_LT(monotonicNs() - start, 1000000000);
}

TEST(StopEvent, WaitUntilWakesOnASetFromAnotherThread) {
  StopEvent event;
  const int64_t start = monotonicNs();
  std::thread setter([&] {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    event.set();
  });
  EXPECT_TRUE(event.waitUntilNs(start + 60000000000LL));
  setter.join();
  EXPECT_LT(monotonicNs() - start, 30000000000LL);
}

TEST(DiskSync, SyncsExistingFileAndFailsOnMissingPath) {
  const std::string path = ::testing::TempDir() + "ml2rec_disk_sync_test.bin";
  {
    std::ofstream out(path, std::ios::binary);
    out << "data";
  }
  EXPECT_TRUE(syncToDisk(path));
  std::remove(path.c_str());
  EXPECT_FALSE(syncToDisk(path));
}

}  // namespace
}  // namespace ml2rec
