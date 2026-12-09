// Names the calling thread, so its CPU use can be told apart. At most 15 characters.
#pragma once

#include <cstddef>
#include <pthread.h>

namespace ml2rec {

template <size_t N>
inline void nameThread(const char (&name)[N]) {
  static_assert(N <= 16, "pthread_setname_np allows at most 15 characters plus NUL");
#if defined(__APPLE__)
  pthread_setname_np(name);
#else
  pthread_setname_np(pthread_self(), name);
#endif
}

}  // namespace ml2rec
