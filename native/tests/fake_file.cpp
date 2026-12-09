#include "fake_file.h"

#include <cerrno>
#include <condition_variable>
#include <mutex>
#include <stdexcept>

#include "checked_disk_file.h"
#include "disk_sync.h"

namespace fake_file {
namespace {

std::mutex gMutex;
std::condition_variable gChanged;
bool gStall = false;
bool gFail = false;
bool gSyncsFail = false;
bool gSyncThrows = false;
int gBlocked = 0;
std::vector<std::string> gSynced;

class StallingFile : public ml2rec::CheckedDiskFile {
 public:
  std::unique_ptr<vrs::FileHandler> makeNew() const override {
    return std::make_unique<StallingFile>();
  }

 protected:
  int doWrite(const void* buffer, size_t length) override {
    {
      std::unique_lock<std::mutex> lock(gMutex);
      ++gBlocked;
      gChanged.notify_all();
      gChanged.wait(lock, [] { return !gStall; });
      --gBlocked;
      if (gFail) {
        lastRWSize_ = 0;
        lastError_ = ENOSPC;
        return ENOSPC;
      }
    }
    return ml2rec::CheckedDiskFile::doWrite(buffer, length);
  }
};

}  // namespace

std::unique_ptr<vrs::WriteFileHandler> create() { return std::make_unique<StallingFile>(); }

void stall() {
  std::lock_guard<std::mutex> lock(gMutex);
  gStall = true;
}

void waitUntilStalled() {
  std::unique_lock<std::mutex> lock(gMutex);
  gChanged.wait(lock, [] { return gStall && gBlocked > 0; });
}

void fail() {
  std::lock_guard<std::mutex> lock(gMutex);
  gFail = true;
}

void resume() {
  std::lock_guard<std::mutex> lock(gMutex);
  gStall = false;
  gFail = false;
  gChanged.notify_all();
}

void failSyncs(bool fail) {
  std::lock_guard<std::mutex> lock(gMutex);
  gSyncsFail = fail;
}

void throwOnNextSync() {
  std::lock_guard<std::mutex> lock(gMutex);
  gSyncThrows = true;
}

std::vector<std::string> takeSynced() {
  std::lock_guard<std::mutex> lock(gMutex);
  return std::move(gSynced);
}

}  // namespace fake_file

namespace ml2rec {

bool syncToDisk(const std::string& path) {
  std::lock_guard<std::mutex> lock(fake_file::gMutex);
  fake_file::gSynced.push_back(path);
  if (fake_file::gSyncThrows) {
    fake_file::gSyncThrows = false;
    throw std::runtime_error("sync");
  }
  return !fake_file::gSyncsFail;
}

}  // namespace ml2rec
