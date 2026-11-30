#include "fake_file.h"

#include <condition_variable>
#include <mutex>

#include <vrs/DiskFile.h>

#include "file_handler.h"

namespace fake_file {
namespace {

std::mutex gMutex;
std::condition_variable gChanged;
bool gStall = false;
int gBlocked = 0;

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

}  // namespace fake_file

namespace ml2rec {

std::unique_ptr<vrs::WriteFileHandler> createFileHandler() {
  return std::make_unique<fake_file::StallingFile>();
}

}  // namespace ml2rec
