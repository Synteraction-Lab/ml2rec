#include "fake_file.h"

#include <condition_variable>
#include <mutex>

#include <vrs/DiskFile.h>

#include "sync_file.h"

namespace fake_file {
namespace {

std::mutex gMutex;
std::condition_variable gChanged;
bool gStall = false;
int gBlocked = 0;
std::vector<std::string> gSynced;

class StallingFile : public vrs::DiskFile {
 public:
  int write(const void* buffer, size_t length) override {
    {
      std::unique_lock<std::mutex> lock(gMutex);
      ++gBlocked;
      gChanged.notify_all();
      gChanged.wait(lock, [] { return !gStall; });
      --gBlocked;
    }
    return vrs::DiskFile::write(buffer, length);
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

void resume() {
  std::lock_guard<std::mutex> lock(gMutex);
  gStall = false;
  gChanged.notify_all();
}

std::vector<std::string> takeSynced() {
  std::lock_guard<std::mutex> lock(gMutex);
  return std::move(gSynced);
}

}  // namespace fake_file

namespace ml2rec {

bool syncFile(const std::string& path) {
  std::lock_guard<std::mutex> lock(fake_file::gMutex);
  fake_file::gSynced.push_back(path);
  return true;
}

}  // namespace ml2rec
