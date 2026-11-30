#include "monotonic_condition.h"

#include <gtest/gtest.h>

#include <chrono>
#include <thread>

namespace ml2rec {
namespace {

TEST(MonotonicCondition, WaitsForTheTimeGiven) {
  std::mutex mutex;
  MonotonicCondition condition;
  std::unique_lock<std::mutex> lock(mutex);
  const auto start = std::chrono::steady_clock::now();
  EXPECT_FALSE(condition.waitForNs(lock, 20000000, [] { return false; }));
  EXPECT_GE(std::chrono::steady_clock::now() - start, std::chrono::milliseconds(20));
}

TEST(MonotonicCondition, WakesOnceThePredicateHolds) {
  std::mutex mutex;
  MonotonicCondition condition;
  bool ready = false;
  std::thread setter([&] {
    std::lock_guard<std::mutex> lock(mutex);
    ready = true;
    condition.notifyOne();
  });
  {
    std::unique_lock<std::mutex> lock(mutex);
    EXPECT_TRUE(condition.waitForNs(lock, 60000000000LL, [&] { return ready; }));
  }
  setter.join();
}

TEST(MonotonicCondition, DoesNotWaitIfThePredicateHolds) {
  std::mutex mutex;
  MonotonicCondition condition;
  std::unique_lock<std::mutex> lock(mutex);
  EXPECT_TRUE(condition.waitForNs(lock, 60000000000LL, [] { return true; }));
}

}  // namespace
}  // namespace ml2rec
