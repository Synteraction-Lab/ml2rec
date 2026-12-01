#include "file_sync.h"

#include <unistd.h>

#include "sync_file.h"
#include "thread_guard.h"
#include "thread_name.h"

namespace ml2rec {
namespace {

constexpr int64_t kIntervalNs = 1000000000LL;

}  // namespace

void FileSync::start(const std::string& path) {
  path_ = path;
  part_ = 0;
  stopping_ = false;
  thread_ = std::thread([this] { guardThread("sync", [this] { run(); }, [] {}); });
}

void FileSync::stop() {
  if (!thread_.joinable()) {
    return;
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stopping_ = true;
  }
  changed_.notifyAll();
  thread_.join();
  // Closing changes the first part too.
  for (int i = 0; i == 0 || access(part(i).c_str(), F_OK) == 0; ++i) {
    syncFile(part(i));
  }
}

std::string FileSync::part(int index) const {
  return index == 0 ? path_ : path_ + "_" + std::to_string(index);
}

void FileSync::run() {
  nameThread("ml2rec-sync");
  const size_t slash = path_.rfind('/');
  // Once, so that a new file is not lost whole.
  syncFile(slash == std::string::npos ? "." : path_.substr(0, slash + 1));
  std::unique_lock<std::mutex> lock(mutex_);
  while (!changed_.waitForNs(lock, kIntervalNs, [this] { return stopping_; })) {
    lock.unlock();
    syncFile(part(part_));
    while (access(part(part_ + 1).c_str(), F_OK) == 0) {
      syncFile(part(++part_));
    }
    lock.lock();
  }
}

}  // namespace ml2rec
