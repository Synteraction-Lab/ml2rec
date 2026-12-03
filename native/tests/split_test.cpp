#include <gtest/gtest.h>

#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <thread>

#include <vrs/RecordFileReader.h>

#include "clock.h"
#include "recording_parts.h"
#include "session.h"
#include "test_config.h"

using namespace ml2rec;

namespace {

const std::string path = ::testing::TempDir() + "ml2rec_split" + std::to_string(getpid()) + ".vrs";

// 6 MB, in parts of 2 MB.
void record(Session& session) {
  const auto config = test_config::Config().video(test_config::kCv, "encoded");
  ASSERT_EQ(session.configure(config.json().c_str()), ML2REC_OK);
  ASSERT_EQ(session.start(path), ML2REC_OK);
  const std::vector<uint8_t> payload(100000, 0x5a);
  for (int i = 0; i < 60; ++i) {
    ml2rec_encoded_frame f{};
    f.capture_t_ns = monotonicNs();
    f.data = payload.data();
    f.size = static_cast<uint32_t>(payload.size());
    f.is_keyframe = 1;
    ASSERT_EQ(session.writeEncoded(0, f), ML2REC_OK);
  }
}

}  // namespace

TEST(Split, ALargeRecordingIsSeveralFiles) {
  Session session({}, nullptr, 2);
  record(session);
  EXPECT_EQ(session.stop(), ML2REC_OK);
  vrs::RecordFileReader reader;
  ASSERT_EQ(reader.openFile(path), 0);
  EXPECT_EQ(reader.getFileChunks().size(), 3u);
  for (auto id : reader.getStreams()) {
    if (reader.getTag(id, "label") == "rgb_cv") {
      EXPECT_EQ(reader.getRecordCount(id, vrs::Record::Type::DATA), 60u);
    }
  }
  for (const char* part : {"", "_1", "_2"}) std::remove((path + part).c_str());
}

TEST(Split, DiscardLeavesNothing) {
  Session session({}, nullptr, 2);
  EXPECT_EQ(session.discard(), ML2REC_ERR_STATE);
  record(session);
  std::this_thread::sleep_for(std::chrono::milliseconds(3500));  // until parts are written
  EXPECT_GE(partPaths(path).size(), 2u);
  EXPECT_EQ(session.discard(), ML2REC_OK);
  EXPECT_TRUE(partPaths(path).empty());
  for (const char* part : {"", "_1", "_2"}) EXPECT_NE(access((path + part).c_str(), F_OK), 0) << part;
  EXPECT_EQ(session.discard(), ML2REC_ERR_STATE);
}

// What the app does once it has stopped: the recording is not wanted.
TEST(Split, DiscardAfterTheStopDeletesTheRecording) {
  Session session({}, nullptr, 2);
  record(session);
  EXPECT_EQ(session.stop(), ML2REC_OK);
  EXPECT_EQ(partPaths(path).size(), 3u);
  EXPECT_EQ(session.discard(), ML2REC_OK);
  EXPECT_TRUE(partPaths(path).empty());
  for (const char* part : {"", "_1", "_2"}) {
    EXPECT_NE(access((path + part).c_str(), F_OK), 0) << part;
  }
  EXPECT_EQ(session.discard(), ML2REC_ERR_STATE);
}

// Whichever comes first, the stop on another thread ends before anything is deleted.
TEST(Split, DiscardWaitsForAStopOnAnotherThread) {
  Session session({}, nullptr, 2);
  record(session);
  std::thread stopper([&] { session.stop(); });
  EXPECT_EQ(session.discard(), ML2REC_OK);
  stopper.join();
  EXPECT_TRUE(partPaths(path).empty());
}

// A session deletes only what it recorded: not what another one records at the same path now.
TEST(Split, DiscardKeepsAnotherRecording) {
  Session first({}, nullptr, 2);
  record(first);
  EXPECT_EQ(first.stop(), ML2REC_OK);
  Session second({}, nullptr, 2);
  record(second);
  EXPECT_EQ(first.discard(), ML2REC_ERR_STATE);
  EXPECT_EQ(second.stop(), ML2REC_OK);
  EXPECT_EQ(partPaths(path).size(), 3u);
  EXPECT_EQ(second.discard(), ML2REC_OK);
  EXPECT_TRUE(partPaths(path).empty());
}
