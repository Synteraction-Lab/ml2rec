// Buffered VRS DiskFile that latches rollover/flush errors and periodically flushes stdio so
// low-rate recordings reach the OS page cache without disabling stdio buffering.
#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>

#include <vrs/DiskFile.h>

namespace ml2rec {

class CheckedDiskFile : public vrs::DiskFile {
 public:
  // Periodic stdio flush cadence so low-rate streams stay within ~1 s of the page cache on kill.
  static constexpr int64_t kDefaultFlushIntervalNs = 1000000000LL;

  explicit CheckedDiskFile(int64_t flushIntervalNs = kDefaultFlushIntervalNs);

  using vrs::DiskFile::create;
  using vrs::DiskFile::overwrite;
  using vrs::DiskFile::write;

  std::unique_ptr<vrs::FileHandler> makeNew() const override;
  int create(const std::string& newFilePath,
             const vrs::FileSpec::Extras& options = {}) override;
  int write(const void* buffer, size_t length) override;
  int overwrite(const void* buffer, size_t length) override;
  int setPos(int64_t offset) override;
  int addChunk() override;
  int close() override;
  int getLastError() const override;

  // Any thread. True while the writer thread is inside a blocking file operation.
  bool isBusy() const { return busy_.load(std::memory_order_acquire); }

 protected:
  // Test seams for injecting write, rollover and flush failures without modifying vendored VRS.
  virtual int doWrite(const void* buffer, size_t length);
  virtual int doAddChunk();
  virtual int doFlushCurrentChunk();

 private:
  struct BusyGuard {
    std::atomic<bool>& flag;
    explicit BusyGuard(std::atomic<bool>& f) : flag(f) {
      flag.store(true, std::memory_order_release);
    }
    ~BusyGuard() { flag.store(false, std::memory_order_release); }
  };

  int64_t flushIntervalNs_;
  int64_t lastFlushNs_ = 0;
  int latchedError_ = 0;
  std::atomic<bool> busy_{false};
};

}  // namespace ml2rec
