#include "checked_disk_file.h"

#include <gtest/gtest.h>

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

#include <vrs/RecordFileReader.h>

#include "clock.h"
#include "manual_clock.h"
#include "session.h"
#include "test_config.h"

namespace ml2rec {
namespace {

class FailingCheckedDiskFile : public CheckedDiskFile {
 public:
  explicit FailingCheckedDiskFile(int addChunkErr, int flushErr = 0,
                                  int64_t flushIntervalNs = kDefaultFlushIntervalNs)
      : CheckedDiskFile(flushIntervalNs), addChunkErr_(addChunkErr), flushErr_(flushErr) {}

 protected:
  int doAddChunk() override {
    return addChunkErr_ != 0 ? addChunkErr_ : CheckedDiskFile::doAddChunk();
  }
  int doFlushCurrentChunk() override {
    return flushErr_ != 0 ? flushErr_ : CheckedDiskFile::doFlushCurrentChunk();
  }

 private:
  int addChunkErr_;
  int flushErr_;
};

off_t fileSize(const std::string& path) {
  struct stat st{};
  return stat(path.c_str(), &st) == 0 ? st.st_size : -1;
}

TEST(CheckedDiskFile, LatchesAddChunkErrorAcrossSubsequentWrites) {
  const std::string path =
      ::testing::TempDir() + "ml2rec_cdf_chunk" + std::to_string(getpid()) + ".vrs";
  FailingCheckedDiskFile file(ENOSPC);
  ASSERT_EQ(file.create(path, {{"io_buffer_size", "131072"}}), 0);
  const std::vector<uint8_t> data(128, 0x42);
  ASSERT_EQ(file.write(data.data(), data.size()), 0);
  EXPECT_EQ(file.addChunk(), ENOSPC);
  // Mirrors RecordFileWriter::writeOneRecord proceeding to write() after a failed addChunk().
  EXPECT_EQ(file.write(data.data(), data.size()), ENOSPC);
  EXPECT_EQ(file.getLastError(), ENOSPC);
  EXPECT_EQ(file.setPos(0), ENOSPC);
  EXPECT_EQ(file.overwrite(data.data(), data.size()), ENOSPC);
  EXPECT_EQ(file.close(), ENOSPC);
  std::remove(path.c_str());
}

TEST(CheckedDiskFile, LatchesPeriodicFlushError) {
  ManualClock clock;
  const std::string path =
      ::testing::TempDir() + "ml2rec_cdf_flush" + std::to_string(getpid()) + ".vrs";
  FailingCheckedDiskFile file(0, EIO, 1000000000LL);
  ASSERT_EQ(file.create(path, {{"io_buffer_size", "131072"}}), 0);
  const std::vector<uint8_t> data(64, 0x11);
  ASSERT_EQ(file.write(data.data(), data.size()), 0);
  clock.advanceMs(1000);
  EXPECT_EQ(file.write(data.data(), data.size()), EIO);
  EXPECT_EQ(file.write(data.data(), data.size()), EIO);
  EXPECT_EQ(file.close(), EIO);
  std::remove(path.c_str());
}

TEST(CheckedDiskFile, BuffersSmallWritesUntilFlushInterval) {
  ManualClock clock;
  const std::string path =
      ::testing::TempDir() + "ml2rec_cdf_buf" + std::to_string(getpid()) + ".vrs";
  CheckedDiskFile file(1000000000LL);
  ASSERT_EQ(file.create(path, {{"io_buffer_size", "131072"}}), 0);
  const std::vector<uint8_t> data(256, 0x7f);
  ASSERT_EQ(file.write(data.data(), data.size()), 0);
  EXPECT_EQ(fileSize(path), 0);  // held in 128 KiB stdio buffer before interval
  clock.advanceMs(1000);
  ASSERT_EQ(file.write(data.data(), data.size()), 0);
  EXPECT_EQ(fileSize(path), 512);  // both writes flushed to OS page cache
  EXPECT_EQ(file.close(), 0);
  std::remove(path.c_str());
}

TEST(CheckedDiskFile, PropagatesRolloverFailureThroughSession) {
  const std::string path =
      ::testing::TempDir() + "ml2rec_cdf_sess" + std::to_string(getpid()) + ".vrs";
  auto file = std::make_unique<FailingCheckedDiskFile>(ENOSPC);
  Session session({}, std::move(file), 1);  // 1 MB chunk rollover
  const auto config = test_config::Config().video(test_config::kCv, "encoded");
  ASSERT_EQ(session.configure(config.json().c_str()), ML2REC_OK);
  ASSERT_EQ(session.start(path), ML2REC_OK);

  const std::vector<uint8_t> payload(100000, 0x5a);
  for (int i = 0; i < 20; ++i) {
    ml2rec_encoded_frame f{};
    f.capture_t_ns = monotonicNs();
    f.data = payload.data();
    f.size = static_cast<uint32_t>(payload.size());
    f.is_keyframe = 1;
    ASSERT_EQ(session.writeEncoded(0, f), ML2REC_OK);
  }
  EXPECT_EQ(session.stop(), ML2REC_ERR_IO);
  for (const char* part : {"", "_1", "_2"}) std::remove((path + part).c_str());
}

// Simulates VRS's EventChannel stuck in a long CLOCK_REALTIME wait after a backward NTP jump.
TEST(CheckedDiskFile, MaintenanceThreadWakesWriterWhenAutoCollectStalls) {
  const std::string path =
      ::testing::TempDir() + "ml2rec_cdf_kick" + std::to_string(getpid()) + ".vrs";
  Session session({}, nullptr, Session::kMaxPartMb, DiskSyncThread::kDefaultIntervalNs, 3600.0);
  ASSERT_EQ(session.configure(test_config::Config().stream("events").json().c_str()), ML2REC_OK);
  ASSERT_EQ(session.start(path), ML2REC_OK);
  ASSERT_EQ(session.mark("ntp_survive", nullptr, 0), ML2REC_OK);
  size_t marks = 0;
  for (int i = 0; i < 65 && marks == 0; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    vrs::RecordFileReader reader;
    if (reader.openFile(path) != 0) continue;
    for (auto id : reader.getStreams()) {
      if (reader.getTag(id, "label") == "events") {
        marks = reader.getRecordCount(id, vrs::Record::Type::DATA);
      }
    }
  }
  EXPECT_EQ(marks, 1u);
  EXPECT_EQ(session.stop(), ML2REC_OK);
  std::remove(path.c_str());
}

}  // namespace
}  // namespace ml2rec
