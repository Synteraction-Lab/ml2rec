#include "device_status.h"

#include <sys/statvfs.h>

namespace ml2rec {

int64_t freeStorageBytes(const char* path) {
  struct statvfs s {};
  return statvfs(path, &s) == 0 ? static_cast<int64_t>(s.f_bavail) * static_cast<int64_t>(s.f_frsize) : -1;
}

}  // namespace ml2rec
