#include "disk_sync.h"

#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

namespace ml2rec {

bool syncToDisk(const std::string& path) {
  int fd = -1;
  do {
    fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
  } while (fd < 0 && errno == EINTR);
  if (fd < 0) {
    return false;
  }
  int rc = 0;
  do {
    rc = fsync(fd);
  } while (rc < 0 && errno == EINTR);
  const bool ok = rc == 0;
#if defined(__linux__)
  // Drop clean pages of the append-only recording so long sessions do not pressure page cache.
  // Directory descriptors return EINVAL here, which is harmless.
  if (ok) {
    (void)posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
  }
#endif
  // Never retry close(2) on EINTR: on Linux the descriptor is already released.
  close(fd);
  return ok;
}

}  // namespace ml2rec
