#include "device_status.h"

#include <sys/statvfs.h>

#include <algorithm>
#include <limits>
#include <string>

namespace ml2rec {
namespace {

int64_t statvfsFreeBytes(const char* path) {
  struct statvfs s {};
  if (statvfs(path, &s) != 0) return -1;
  const uint64_t bytes = static_cast<uint64_t>(s.f_bavail) * static_cast<uint64_t>(s.f_frsize);
  return static_cast<int64_t>(
      std::min<uint64_t>(bytes, static_cast<uint64_t>(std::numeric_limits<int64_t>::max())));
}

}  // namespace

int64_t freeStorageBytes(const char* path) {
  if (path == nullptr || path[0] == '\0') return -1;
  const int64_t direct = statvfsFreeBytes(path);
  if (direct >= 0) return direct;
  // Before the recording file is created, query its parent directory.
  const std::string p(path);
  const size_t slash = p.find_last_of('/');
  const std::string dir =
      slash == std::string::npos ? "." : (slash == 0 ? "/" : p.substr(0, slash));
  return statvfsFreeBytes(dir.c_str());
}

}  // namespace ml2rec
