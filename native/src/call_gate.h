// Lets calls in from other threads until it is closed. close() returns once the last one has left, so
// what they use can then be taken apart. Entering never waits.
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>

namespace ml2rec {

class CallGate {
 public:
  // A call's stay. Converts to false if the gate was closed.
  class Pass {
   public:
    explicit Pass(CallGate& gate) : gate_(gate), in_((gate.state_.fetch_add(1) & kClosed) == 0) {
      if (!in_) gate_.state_.fetch_sub(1);
    }
    ~Pass() {
      if (in_) gate_.state_.fetch_sub(1);
    }
    Pass(const Pass&) = delete;
    Pass& operator=(const Pass&) = delete;
    explicit operator bool() const { return in_; }

   private:
    CallGate& gate_;
    const bool in_;
  };

  void open() { state_.fetch_and(~kClosed); }
  void close() {
    state_.fetch_or(kClosed);
    while (state_.load() != kClosed) {
      std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
  }

 private:
  static constexpr uint32_t kClosed = 1u << 31;
  std::atomic<uint32_t> state_{kClosed};  // the number of calls inside, and kClosed
};

}  // namespace ml2rec
