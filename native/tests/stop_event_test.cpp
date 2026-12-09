// The real StopEvent, which the test core replaces: only this file's program has it.
#include "stop_event.h"

#include <gtest/gtest.h>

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
