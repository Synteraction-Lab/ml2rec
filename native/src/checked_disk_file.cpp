#include "checked_disk_file.h"

#include <vrs/DiskFileChunk.hpp>

#include "clock.h"

namespace ml2rec {

CheckedDiskFile::CheckedDiskFile(int64_t flushIntervalNs) : flushIntervalNs_(flushIntervalNs) {}

std::unique_ptr<vrs::FileHandler> CheckedDiskFile::makeNew() const {
  return std::make_unique<CheckedDiskFile>(flushIntervalNs_);
}

int CheckedDiskFile::create(const std::string& newFilePath,
                            const vrs::FileSpec::Extras& options) {
  const BusyGuard guard(busy_);
  latchedError_ = 0;
  lastFlushNs_ = monotonicNs();
  const int err = vrs::DiskFile::create(newFilePath, options);
  if (err != 0) {
    latchedError_ = err;
  }
  return err;
}

int CheckedDiskFile::write(const void* buffer, size_t length) {
  if (latchedError_ != 0) {
    lastRWSize_ = 0;
    lastError_ = latchedError_;
    return latchedError_;
  }
  const BusyGuard guard(busy_);
  const int err = doWrite(buffer, length);
  if (err != 0) {
    latchedError_ = err;
    lastError_ = err;
    return err;
  }
  if (flushIntervalNs_ >= 0) {
    const int64_t now = monotonicNs();
    if (now - lastFlushNs_ >= flushIntervalNs_) {
      lastFlushNs_ = now;
      const int flushErr = doFlushCurrentChunk();
      if (flushErr != 0) {
        latchedError_ = flushErr;
        lastError_ = flushErr;
        return flushErr;
      }
    }
  }
  return 0;
}

int CheckedDiskFile::overwrite(const void* buffer, size_t length) {
  if (latchedError_ != 0) {
    lastRWSize_ = 0;
    lastError_ = latchedError_;
    return latchedError_;
  }
  const BusyGuard guard(busy_);
  const int err = vrs::DiskFile::overwrite(buffer, length);
  if (err != 0) {
    latchedError_ = err;
  }
  return err;
}

int CheckedDiskFile::setPos(int64_t offset) {
  if (latchedError_ != 0) {
    lastError_ = latchedError_;
    return latchedError_;
  }
  const BusyGuard guard(busy_);
  const int err = vrs::DiskFile::setPos(offset);
  if (err != 0) {
    latchedError_ = err;
  }
  return err;
}

int CheckedDiskFile::addChunk() {
  if (latchedError_ != 0) {
    lastError_ = latchedError_;
    return latchedError_;
  }
  const BusyGuard guard(busy_);
  // RecordFileWriter::writeOneRecord ignores addChunk()'s return code and proceeds to write(),
  // where DiskFile::write() would reset lastError_ to 0. Latching here propagates rollover errors.
  const int err = doAddChunk();
  if (err != 0) {
    latchedError_ = err;
    lastError_ = err;
  }
  return err;
}

int CheckedDiskFile::close() {
  const BusyGuard guard(busy_);
  const int err = vrs::DiskFile::close();
  if (latchedError_ != 0) {
    lastError_ = latchedError_;
    return latchedError_;
  }
  if (err != 0) {
    latchedError_ = err;
  }
  return err;
}

int CheckedDiskFile::getLastError() const {
  return latchedError_ != 0 ? latchedError_ : vrs::DiskFile::getLastError();
}

int CheckedDiskFile::doWrite(const void* buffer, size_t length) {
  return vrs::DiskFile::write(buffer, length);
}

int CheckedDiskFile::doAddChunk() { return vrs::DiskFile::addChunk(); }

int CheckedDiskFile::doFlushCurrentChunk() {
  return currentChunk_ != nullptr && currentChunk_->isOpened() ? currentChunk_->flush() : 0;
}

}  // namespace ml2rec
