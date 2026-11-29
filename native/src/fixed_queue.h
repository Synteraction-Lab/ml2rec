// A first-in first-out queue with a fixed capacity: no allocation after construction.
#pragma once

#include <array>
#include <cstddef>

namespace ml2rec {

template <typename T, size_t Capacity>
class FixedQueue {
 public:
  bool empty() const { return size_ == 0; }
  bool full() const { return size_ == Capacity; }
  size_t size() const { return size_; }
  // The i-th oldest item.
  T& operator[](size_t i) { return items_[(first_ + i) % Capacity]; }
  T& front() { return (*this)[0]; }

  // Makes room by dropping the oldest item. Returns whether it did.
  bool push(const T& item) {
    const bool dropped = full();
    if (dropped) {
      pop();
    }
    (*this)[size_++] = item;
    return dropped;
  }
  void pop() {
    first_ = (first_ + 1) % Capacity;
    --size_;
  }
  // Removes an item, keeping the order. Returns whether it was there.
  bool remove(const T& item) {
    for (size_t i = 0; i < size_; ++i) {
      if ((*this)[i] == item) {
        for (; i + 1 < size_; ++i) {
          (*this)[i] = (*this)[i + 1];
        }
        --size_;
        return true;
      }
    }
    return false;
  }
  void clear() { size_ = 0; }

 private:
  std::array<T, Capacity> items_{};
  size_t first_ = 0;
  size_t size_ = 0;
};

}  // namespace ml2rec
