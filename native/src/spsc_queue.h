// A queue with a fixed capacity between one producer and one consumer thread. Neither ever waits.
#pragma once

#include <array>
#include <atomic>
#include <cstddef>

namespace ml2rec {

template <typename T, size_t Capacity>
class SpscQueue {
 public:
  // Producer. False if it is full.
  bool push(const T& item) {
    const size_t tail = tail_.load(std::memory_order_relaxed);
    if (tail - head_.load(std::memory_order_acquire) == Capacity) {
      return false;
    }
    items_[tail % Capacity] = item;
    tail_.store(tail + 1, std::memory_order_release);
    return true;
  }

  // Consumer. False if it is empty.
  bool pop(T* out) {
    const size_t head = head_.load(std::memory_order_relaxed);
    if (head == tail_.load(std::memory_order_acquire)) {
      return false;
    }
    *out = items_[head % Capacity];
    head_.store(head + 1, std::memory_order_release);
    return true;
  }

  // Consumer. False if it is empty.
  bool peek(T* out) const {
    const size_t head = head_.load(std::memory_order_relaxed);
    if (head == tail_.load(std::memory_order_acquire)) {
      return false;
    }
    *out = items_[head % Capacity];
    return true;
  }

  // Consumer.
  bool empty() const {
    return head_.load(std::memory_order_relaxed) == tail_.load(std::memory_order_acquire);
  }

 private:
  std::array<T, Capacity> items_{};
  std::atomic<size_t> head_{0};
  std::atomic<size_t> tail_{0};
};

}  // namespace ml2rec
