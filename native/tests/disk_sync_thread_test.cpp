#include <gtest/gtest.h>

#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <thread>

#include <vrs/RecordFileReader.h>

#include "clock.h"
#include "fake_file.h"
#include "session.h"
#include "test_config.h"

namespace {

using namespace ml2rec;

constexpr uint32_t kFrameBytes = 100000;
constexpr int64_t kFastSyncNs = 1000000000LL;  // 1 s override so tests finish quickly

class DiskSyncThreadTest : public ::testing::Test {
 protected:
  DiskSyncThreadTest() { fake_file::takeSynced(); }
  ~DiskSyncThreadTest() override {
    fake_file::failSyncs(false);
    for (const char* part : {"", "_1", "_2", "_3"}) std::remove((path_ + part).c_str());
  }
  void start(Session& session) {
    const auto config = test_config::Config().video(test_config::kCv, "encoded");
    ASSERT_EQ(session.configure(config.json().c_str()), ML2REC_OK);
    ASSERT_EQ(session.start(path_), ML2REC_OK);
  }
  void write(Session& session, int frames) {
    static const std::vector<uint8_t> payload(kFrameBytes, 0x5a);
    for (int i = 0; i < frames; ++i) {
      ml2rec_encoded_frame f{};
      f.capture_t_ns = monotonicNs();
      f.data = payload.data();
      f.size = kFrameBytes;
      f.is_keyframe = 1;
      ASSERT_EQ(session.writeEncoded(0, f), ML2REC_OK);
    }
  }
  static int count(const std::vector<std::string>& paths, const std::string& path) {
    return static_cast<int>(std::count(paths.begin(), paths.end(), path));
  }

  const std::string folder_ = ::testing::TempDir();
  const std::string path_ = folder_ + "ml2rec_sync" + std::to_string(getpid()) + ".vrs";
};

TEST_F(DiskSyncThreadTest, DefaultIntervalIsTenSeconds) {
  EXPECT_EQ(DiskSyncThread::kDefaultIntervalNs, 10000000000LL);
  Session session;
  start(session);
  std::this_thread::sleep_for(std::chrono::milliseconds(1500));
  const std::vector<std::string> synced = fake_file::takeSynced();
  EXPECT_EQ(synced, std::vector<std::string>{folder_});  // folder only; no 1 Hz file fsync
  EXPECT_EQ(session.stop(), ML2REC_OK);
  EXPECT_EQ(fake_file::takeSynced(), std::vector<std::string>{path_});
}

TEST_F(DiskSyncThreadTest, SyncsTheFolderThenTheFileAtEachIntervalAndAtTheEnd) {
  Session session({}, nullptr, Session::kMaxPartMb, kFastSyncNs);
  start(session);
  std::this_thread::sleep_for(std::chrono::milliseconds(2500));
  std::vector<std::string> synced = fake_file::takeSynced();
  ASSERT_FALSE(synced.empty());
  EXPECT_EQ(synced[0], folder_);
  EXPECT_EQ(count(synced, path_), 2);
  EXPECT_EQ(session.stop(), ML2REC_OK);
  EXPECT_EQ(fake_file::takeSynced(), std::vector<std::string>{path_});
}

TEST_F(DiskSyncThreadTest, ReportsASyncThatFailed) {
  Session session({}, nullptr, Session::kMaxPartMb, kFastSyncNs);
  start(session);
  ml2rec_health health{};
  ASSERT_EQ(session.health(&health), ML2REC_OK);
  EXPECT_EQ(health.sync_failed, 0u);
  fake_file::failSyncs(true);
  std::this_thread::sleep_for(std::chrono::milliseconds(1500));
  fake_file::failSyncs(false);
  ASSERT_EQ(session.health(&health), ML2REC_OK);
  EXPECT_EQ(health.sync_failed, 1u);
  // The later syncs work, but what the failed one had to keep may be lost.
  EXPECT_EQ(session.stop(), ML2REC_ERR_IO);
}

// The thread syncs nothing more: the recording is not safe from a power cut.
TEST_F(DiskSyncThreadTest, ASyncThreadThatThrowsFailsTheSync) {
  Session session({}, nullptr, Session::kMaxPartMb, kFastSyncNs);
  start(session);
  fake_file::throwOnNextSync();
  std::this_thread::sleep_for(std::chrono::milliseconds(1500));
  ml2rec_health health{};
  ASSERT_EQ(session.health(&health), ML2REC_OK);
  EXPECT_EQ(health.sync_failed, 1u);
  EXPECT_EQ(session.stop(), ML2REC_ERR_IO);
}

TEST_F(DiskSyncThreadTest, AFailedLastSyncFailsTheStop) {
  Session session({}, nullptr, Session::kMaxPartMb, kFastSyncNs);
  start(session);
  std::this_thread::sleep_for(std::chrono::milliseconds(1500));
  ml2rec_health health{};
  ASSERT_EQ(session.health(&health), ML2REC_OK);
  EXPECT_EQ(health.sync_failed, 0u);
  fake_file::failSyncs(true);
  EXPECT_EQ(session.stop(), ML2REC_ERR_IO);
}

TEST_F(DiskSyncThreadTest, SplitsALargeRecordingAndSyncsEveryPart) {
  Session session({}, nullptr, 2, kFastSyncNs);
  start(session);
  // 5 MB, which are written 2 s later.
  write(session, 50);
  std::this_thread::sleep_for(std::chrono::milliseconds(4200));
  std::vector<std::string> synced = fake_file::takeSynced();
  EXPECT_GE(count(synced, path_ + "_1"), 1);
  // Once the second part exists, the first is synced again (its last bytes), then the folder.
  const auto second = std::find(synced.begin(), synced.end(), path_ + "_1");
  ASSERT_GE(second - synced.begin(), 2);
  EXPECT_EQ(*(second - 2), path_);
  EXPECT_EQ(*(second - 1), folder_);
  write(session, 10);
  EXPECT_EQ(session.stop(), ML2REC_OK);
  synced = fake_file::takeSynced();
  for (const char* part : {"", "_1", "_2"}) EXPECT_GE(count(synced, path_ + part), 1) << part;

  vrs::RecordFileReader reader;
  ASSERT_EQ(reader.openFile(path_), 0);
  EXPECT_EQ(reader.getFileChunks().size(), 3u);
  for (auto id : reader.getStreams()) {
    if (reader.getTag(id, "label") == "rgb_cv") {
      EXPECT_EQ(reader.getRecordCount(id, vrs::Record::Type::DATA), 60u);
    }
  }
}

// Records wait 2 s before they are written, so the stop writes these parts.
TEST_F(DiskSyncThreadTest, SyncsTheFolderOfPartsMadeByTheStop) {
  Session session({}, nullptr, 2);
  start(session);
  write(session, 50);
  fake_file::takeSynced();
  EXPECT_EQ(session.stop(), ML2REC_OK);
  const std::vector<std::string> synced = fake_file::takeSynced();
  EXPECT_GE(count(synced, path_ + "_2"), 1);
  EXPECT_EQ(synced.back(), folder_);
}

// What the writer has written is in the file, not in a buffer that a crash would lose.
TEST_F(DiskSyncThreadTest, WrittenRecordsReachTheFileWhileRecording) {
  Session session;
  ASSERT_EQ(session.configure(test_config::Config().stream("events").json().c_str()), ML2REC_OK);
  ASSERT_EQ(session.start(path_), ML2REC_OK);
  ASSERT_EQ(session.mark("a", nullptr, 0), ML2REC_OK);
  size_t marks = 0;
  for (int i = 0; i < 60 && marks == 0; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    vrs::RecordFileReader reader;  // of a file without an index yet, as after a crash
    if (reader.openFile(path_) != 0) continue;
    for (auto id : reader.getStreams()) {
      if (reader.getTag(id, "label") == "events") {
        marks = reader.getRecordCount(id, vrs::Record::Type::DATA);
      }
    }
  }
  EXPECT_EQ(marks, 1u);
  EXPECT_EQ(session.stop(), ML2REC_OK);
}

}  // namespace
