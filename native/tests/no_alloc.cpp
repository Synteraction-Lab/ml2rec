#include "no_alloc.h"

#include <algorithm>
#include <cstdlib>
#include <new>

namespace {

thread_local int gNoAllocDepth = 0;
thread_local size_t gNoAllocCount = 0;
thread_local bool gNoMemory = false;

void* allocateRaw(size_t size, size_t alignment) noexcept {
  if (gNoAllocDepth > 0) {
    ++gNoAllocCount;
  }
  if (gNoMemory) {
    return nullptr;
  }
  const size_t bytes = size > 0 ? size : 1;
  if (alignment <= alignof(std::max_align_t)) {
    return std::malloc(bytes);
  }
  // posix_memalign requires a power-of-two alignment at least sizeof(void*).
  const size_t aligned = std::max(alignment, sizeof(void*));
  void* ptr = nullptr;
  if (posix_memalign(&ptr, aligned, bytes) != 0) {
    return nullptr;
  }
  return ptr;
}

void* allocateOrThrow(size_t size, size_t alignment) {
  void* ptr = allocateRaw(size, alignment);
  if (ptr == nullptr) {
    throw std::bad_alloc();
  }
  return ptr;
}

}  // namespace

namespace ml2rec::test {

ScopedNoAlloc::ScopedNoAlloc() : startCount_(gNoAllocCount) { ++gNoAllocDepth; }

ScopedNoAlloc::~ScopedNoAlloc() { --gNoAllocDepth; }

size_t ScopedNoAlloc::allocations() const { return gNoAllocCount - startCount_; }

ScopedNoMemory::ScopedNoMemory() : prev_(gNoMemory) { gNoMemory = true; }

ScopedNoMemory::~ScopedNoMemory() { gNoMemory = prev_; }

}  // namespace ml2rec::test

void* operator new(size_t size) { return allocateOrThrow(size, alignof(std::max_align_t)); }

void* operator new(size_t size, const std::nothrow_t&) noexcept {
  return allocateRaw(size, alignof(std::max_align_t));
}

void* operator new[](size_t size) { return allocateOrThrow(size, alignof(std::max_align_t)); }

void* operator new[](size_t size, const std::nothrow_t&) noexcept {
  return allocateRaw(size, alignof(std::max_align_t));
}

void* operator new(size_t size, std::align_val_t alignment) {
  return allocateOrThrow(size, static_cast<size_t>(alignment));
}

void* operator new(size_t size, std::align_val_t alignment, const std::nothrow_t&) noexcept {
  return allocateRaw(size, static_cast<size_t>(alignment));
}

void* operator new[](size_t size, std::align_val_t alignment) {
  return allocateOrThrow(size, static_cast<size_t>(alignment));
}

void* operator new[](size_t size, std::align_val_t alignment, const std::nothrow_t&) noexcept {
  return allocateRaw(size, static_cast<size_t>(alignment));
}

void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, size_t) noexcept { std::free(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { std::free(p); }
void operator delete(void* p, std::align_val_t) noexcept { std::free(p); }
void operator delete(void* p, size_t, std::align_val_t) noexcept { std::free(p); }
void operator delete(void* p, std::align_val_t, const std::nothrow_t&) noexcept { std::free(p); }

void operator delete[](void* p) noexcept { std::free(p); }
void operator delete[](void* p, size_t) noexcept { std::free(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { std::free(p); }
void operator delete[](void* p, std::align_val_t) noexcept { std::free(p); }
void operator delete[](void* p, size_t, std::align_val_t) noexcept { std::free(p); }
void operator delete[](void* p, std::align_val_t, const std::nothrow_t&) noexcept { std::free(p); }
