// Keeps what VRS has written safe from a power cut: VRS itself never syncs its files to the disk.
#pragma once

#include <mutex>
#include <string>
#include <thread>

#include "monotonic_condition.h"

namespace ml2rec {

// Syncs a recording about once a second, on a thread of its own: a sync can take long, and the clock pairs
// are due every second. VRS splits a recording into path, path_1, path_2 and so on.
class FileSync {
 public:
  ~FileSync() { stop(); }

  // Once the file exists.
  void start(const std::string& path);
  // Once the file is closed: joins the thread, then syncs every part.
  void stop();

 private:
  std::string part(int index) const;
  void run();

  std::string path_;
  std::thread thread_;
  std::mutex mutex_;
  MonotonicCondition changed_;
  bool stopping_ = false;
  int part_ = 0;  // the one being written
};

}  // namespace ml2rec
