#include "file_sync.h"

#include <unistd.h>

#include "sync_file.h"
#include "thread_guard.h"
#include "thread_name.h"

namespace ml2rec {
namespace {

constexpr int64_t kIntervalNs = 1000000000LL;

bool exists(const std::string& path) { return access(path.c_str(), F_OK) == 0; }

}  // namespace

std::string partPath(const std::string& path, int index) {
  return index == 0 ? path : path + "_" + std::to_string(index);
}

std::vector<std::string> partPaths(const std::string& path) {
  std::vector<std::string> paths;
  for (int i = 0; exists(partPath(path, i)); ++i) paths.push_back(partPath(path, i));
  return paths;
}

void FileSync::start(const std::string& path) {
  path_ = path;
  const size_t slash = path.rfind('/');
  folder_ = slash == std::string::npos ? "." : path.substr(0, slash + 1);
  part_ = 0;
  stopping_ = false;
  failed_ = false;
  thread_ = std::thread([this] { guardThread("sync", [this] { run(); }, [] {}); });
}

bool FileSync::stop() {
  if (!thread_.joinable()) {
    return !failed_;
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stopping_ = true;
  }
  changed_.notifyAll();
  thread_.join();
  // Closing changes the first part too.
  for (const std::string& part : partPaths(path_)) {
    sync(part);
  }
  return !failed_;
}

void FileSync::sync(const std::string& path) {
  if (!syncFile(path)) {
    failed_ = true;
  }
}

void FileSync::run() {
  nameThread("ml2rec-sync");
  // Once, so that a new file is not lost whole.
  sync(folder_);
  std::unique_lock<std::mutex> lock(mutex_);
  while (!changed_.waitForNs(lock, kIntervalNs, [this] { return stopping_; })) {
    lock.unlock();
    sync(partPath(path_, part_));
    while (exists(partPath(path_, part_ + 1))) {
      sync(partPath(path_, ++part_));
    }
    lock.lock();
  }
}

}  // namespace ml2rec
