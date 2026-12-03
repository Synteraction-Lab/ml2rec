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
#if defined(__linux__)
  // Drop clean pages of the append-only recording so long sessions do not pressure page cache.
  // Directory descriptors return EINVAL here, which is harmless.
  if (ok) {
    (void)posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
  }
#endif
  close(fd);
  return ok;
}

}  // namespace ml2rec
