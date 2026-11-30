// The real StopEvent, which the test core replaces: only this file's program has it.
#include "stop_event.h"

#include <gtest/gtest.h>

#include <thread>

#include "clock.h"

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
  EXPECT_TRUE(event.isSet());
  EXPECT_TRUE(event.waitForNs(60000000000LL));
}

}  // namespace
}  // namespace ml2rec
