#include <gtest/gtest.h>

#include <cstdio>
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

TEST(CApi, AStartNeedsTheConsentTags) {
  const std::string path = ::testing::TempDir() + "ml2rec_consent.vrs";
  ml2rec_session* s = nullptr;
  ASSERT_EQ(ml2rec_session_create(&s), ML2REC_OK);
  const char* config = "{\"version\": 1, \"streams\": {\"stats\": {}}}";
  ASSERT_EQ(ml2rec_session_configure(s, config), ML2REC_OK);
  EXPECT_EQ(ml2rec_session_start(s, path.c_str()), ML2REC_ERR_INVALID_ARG);
  EXPECT_NE(std::string(ml2rec_last_error()).find("consent"), std::string::npos);
  ASSERT_EQ(ml2rec_session_set_tag(s, "consent", "yes"), ML2REC_OK);  // not a value it knows
  EXPECT_EQ(ml2rec_session_start(s, path.c_str()), ML2REC_ERR_INVALID_ARG);
  ASSERT_EQ(ml2rec_session_set_tag(s, "consent", "obtained"), ML2REC_OK);
  EXPECT_EQ(ml2rec_session_start(s, path.c_str()), ML2REC_ERR_INVALID_ARG);
  EXPECT_NE(std::string(ml2rec_last_error()).find("protocol_id"), std::string::npos);
  ASSERT_EQ(ml2rec_session_set_tag(s, "protocol_id", "p01"), ML2REC_OK);
  EXPECT_EQ(ml2rec_session_start(s, path.c_str()), ML2REC_OK);
  EXPECT_EQ(ml2rec_session_stop(s), ML2REC_OK);
  ml2rec_session_destroy(s);
  std::remove(path.c_str());
}

}  // namespace
