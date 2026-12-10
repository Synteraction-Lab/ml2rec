#include "sampler.h"

#include <gtest/gtest.h>

#include <mutex>
#include <vector>

#include "clock.h"
#include "fake_openxr.h"
#include "manual_clock.h"
#include "xr_reader.h"

namespace ml2rec {
namespace {

class Recorded : public Sampled {
 public:
  explicit Recorded(int64_t periodNs) : periodNs_(periodNs) {}
  void sampleFailed() override {}
  int64_t sample(const SampleTime& now) override {
    std::lock_guard<std::mutex> lock(mutex_);
    calls_.push_back(now);
    return periodNs_ == kWithAnyWake ? kWithAnyWake : now.tNs + periodNs_;
  }
  std::vector<SampleTime> calls() {
    std::lock_guard<std::mutex> lock(mutex_);
    return calls_;
  }

 private:
  const int64_t periodNs_;
  std::mutex mutex_;
  std::vector<SampleTime> calls_;
};

class SamplerTest : public ::testing::Test {
 protected:
  SamplerTest() { fake_xr::install(); }
  void run(std::vector<Recorded*> streams, int64_t ms) {
    for (Recorded* s : streams) sampler_.add(s);
    sampler_.start();
    clock_.waitForSleepers(1);
    clock_.advanceMs(ms);
    sampler_.stop();
  }
  ManualClock clock_;
  Sampler sampler_;
};

TEST_F(SamplerTest, CallsAStreamWhenItAskedFor) {
  Recorded stream(4000000);
  run({&stream}, 100);
  const std::vector<SampleTime> calls = stream.calls();
  ASSERT_EQ(calls.size(), 26u);
  for (size_t i = 1; i < calls.size(); ++i) {
    EXPECT_EQ(calls[i].tNs - calls[i - 1].tNs, 4000000);
  }
}

TEST_F(SamplerTest, EachStreamHasItsOwnTime) {
  Recorded fast(2000000), slow(8000000);
  run({&fast, &slow}, 80);
  EXPECT_EQ(fast.calls().size(), 41u);
  EXPECT_EQ(slow.calls().size(), 11u);
}

TEST_F(SamplerTest, AStreamCanComeAlongWithAnyWake) {
  Recorded timed(5000000), along(Sampled::kWithAnyWake);
  run({&timed, &along}, 100);
  EXPECT_EQ(along.calls().size(), timed.calls().size());
}

TEST_F(SamplerTest, NeverSleepsLongerThanItsLimit) {
  Recorded wrong(60000000000LL), along(Sampled::kWithAnyWake);
  run({&wrong, &along}, 100);
  EXPECT_EQ(wrong.calls().size(), 1u);
  EXPECT_EQ(along.calls().size(), 11u);
}

TEST_F(SamplerTest, DoesNotSpinForATimeInThePast) {
  Recorded past(-1000000000LL);
  run({&past}, 100);
  EXPECT_LE(past.calls().size(), 201u);
}

// Asks for the next point of a fixed grid, which is not a whole period after the wake.
class OnAGrid : public Sampled {
 public:
  OnAGrid(int64_t originNs, int64_t periodNs) : originNs_(originNs), periodNs_(periodNs) {}
  void sampleFailed() override {}
  int64_t sample(const SampleTime& now) override {
    std::lock_guard<std::mutex> lock(mutex_);
    calls_.push_back(now.tNs);
    return originNs_ + ((now.tNs - originNs_) / periodNs_ + 1) * periodNs_;
  }
  std::vector<int64_t> calls() {
    std::lock_guard<std::mutex> lock(mutex_);
    return calls_;
  }

 private:
  const int64_t originNs_;
  const int64_t periodNs_;
  std::mutex mutex_;
  std::vector<int64_t> calls_;
};

TEST_F(SamplerTest, WakesAtTheAbsoluteTimeAStreamAsksFor) {
  const int64_t originNs = monotonicNs() + 1300000;
  OnAGrid stream(originNs, 3000000);
  sampler_.add(&stream);
  sampler_.start();
  clock_.waitForSleepers(1);
  clock_.advanceMs(60);
  sampler_.stop();
  const std::vector<int64_t> calls = stream.calls();
  ASSERT_EQ(calls.size(), 20u);
  for (size_t i = 1; i < calls.size(); ++i) {
    EXPECT_EQ((calls[i] - originNs) % 3000000, 0) << i;
  }
}

TEST_F(SamplerTest, SleepsAtLeastHalfAMillisecondToCatchUp) {
  Recorded past(-1000000000LL);
  run({&past}, 100);
  const std::vector<SampleTime> calls = past.calls();
  ASSERT_EQ(calls.size(), 201u);
  for (size_t i = 1; i < calls.size(); ++i) {
    EXPECT_EQ(calls[i].tNs - calls[i - 1].tNs, 500000) << i;
  }
}

TEST_F(SamplerTest, StartsAgainAfterAStop) {
  Recorded stream(4000000);
  run({&stream}, 40);
  const size_t before = stream.calls().size();
  clock_.advanceMs(100);
  EXPECT_EQ(stream.calls().size(), before);
  run({}, 40);
  EXPECT_GE(stream.calls().size(), before + 10);
}

TEST_F(SamplerTest, GivesBothClocksAndTheSession) {
  Recorded stream(4000000);
  run({&stream}, 20);
  for (const SampleTime& call : stream.calls()) {
    EXPECT_EQ(call.xrTime - call.tNs, fake_xr::gXrOffsetNs);
    EXPECT_EQ(call.generation, XrReader::get().generation());
  }
}

TEST_F(SamplerTest, WaitsForOpenXr) {
  const ml2rec_xr_handles none{};
  ml2rec_xr_set_handles(&none);
  Recorded stream(4000000);
  run({&stream}, 100);
  EXPECT_TRUE(stream.calls().empty());
  fake_xr::install();
}

}  // namespace
}  // namespace ml2rec
