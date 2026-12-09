#include "monotonic_condition.h"

#include <gtest/gtest.h>

#include <chrono>
#include <limits>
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

TEST(MonotonicCondition, ZeroAndNegativeTimeoutsReturnImmediately) {
  std::mutex mutex;
  MonotonicCondition condition;
  std::unique_lock<std::mutex> lock(mutex);
  EXPECT_FALSE(condition.waitForNs(lock, 0, [] { return false; }));
  EXPECT_FALSE(condition.waitForNs(lock, -1, [] { return false; }));
  EXPECT_FALSE(condition.waitForNs(lock, std::numeric_limits<int64_t>::min(), [] { return false; }));
  EXPECT_TRUE(condition.waitForNs(lock, 0, [] { return true; }));
  EXPECT_TRUE(condition.waitForNs(lock, -100, [] { return true; }));
}

TEST(MonotonicCondition, OverflowingTimeoutSaturatesAndWakesOnNotify) {
  std::mutex mutex;
  MonotonicCondition condition;
  bool ready = false;
  std::thread setter([&] {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    std::lock_guard<std::mutex> lock(mutex);
    ready = true;
    condition.notifyOne();
  });
  {
    std::unique_lock<std::mutex> lock(mutex);
    EXPECT_TRUE(condition.waitForNs(lock, std::numeric_limits<int64_t>::max(), [&] { return ready; }));
  }
  setter.join();
}

TEST(MonotonicCondition, WaitUntilNsHandlesPastNegativeAndFutureDeadlines) {
  std::mutex mutex;
  MonotonicCondition condition;
  std::unique_lock<std::mutex> lock(mutex);
  EXPECT_FALSE(condition.waitUntilNs(lock, 0, [] { return false; }));
  EXPECT_FALSE(condition.waitUntilNs(lock, -500, [] { return false; }));
  EXPECT_FALSE(condition.waitUntilNs(lock, MonotonicCondition::nowNs() - 1000000, [] { return false; }));
  EXPECT_TRUE(condition.waitUntilNs(lock, -500, [] { return true; }));

  const auto start = std::chrono::steady_clock::now();
  EXPECT_FALSE(condition.waitUntilNs(lock, MonotonicCondition::nowNs() + 15000000, [] { return false; }));
  EXPECT_GE(std::chrono::steady_clock::now() - start, std::chrono::milliseconds(15));
}

TEST(MonotonicCondition, UnboundedWaitWakesOnNotify) {
  std::mutex mutex;
  MonotonicCondition condition;
  bool ready = false;
  std::thread setter([&] {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    std::lock_guard<std::mutex> lock(mutex);
    ready = true;
    condition.notifyOne();
  });
  {
    std::unique_lock<std::mutex> lock(mutex);
    condition.wait(lock, [&] { return ready; });
  }
  setter.join();
  EXPECT_TRUE(ready);
}

}  // namespace
}  // namespace ml2rec
