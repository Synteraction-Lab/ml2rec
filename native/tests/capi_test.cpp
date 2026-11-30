#include <gtest/gtest.h>

#include <cstdlib>
#include <new>
#include <string>

#include "ml2rec/ml2rec.h"

namespace {

// Allocations on this thread fail while it is set, as when memory has run out.
thread_local bool gNoMemory = false;

}  // namespace

void* operator new(size_t size) {
  void* p = gNoMemory ? nullptr : std::malloc(size > 0 ? size : 1);
  if (p == nullptr) {
    throw std::bad_alloc();
  }
  return p;
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, size_t) noexcept { std::free(p); }

namespace {

TEST(CApi, ReportsThatMemoryHasRunOut) {
  ml2rec_session* s = nullptr;
  ASSERT_EQ(ml2rec_session_create(&s), ML2REC_OK);
  const std::string value(1000, 'x');
  gNoMemory = true;
  int32_t status = ML2REC_OK;
  bool threw = false;
  try {
    status = ml2rec_session_set_tag(s, "key", value.c_str());
  } catch (...) {
    threw = true;
  }
  gNoMemory = false;
  EXPECT_FALSE(threw) << "an exception crossed the C API";
  EXPECT_EQ(status, ML2REC_ERR_INTERNAL);
  EXPECT_EQ(std::string(ml2rec_last_error()).find("session_set_tag: "), 0u) << ml2rec_last_error();
  ml2rec_session_destroy(s);
}

}  // namespace
