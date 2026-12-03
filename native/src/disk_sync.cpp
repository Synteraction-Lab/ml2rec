#include "disk_sync.h"

#include <fcntl.h>
#include <unistd.h>

namespace ml2rec {

bool syncToDisk(const std::string& path) {
  const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) {
    return false;
  }
  const bool ok = fsync(fd) == 0;
  close(fd);
  return ok;
}

}  // namespace ml2rec
