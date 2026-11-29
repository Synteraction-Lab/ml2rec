// Names the calling thread, so its CPU use can be told apart. At most 15 characters.
#pragma once

#include <pthread.h>

namespace ml2rec {

inline void nameThread(const char* name) {
#if defined(__APPLE__)
  pthread_setname_np(name);
#else
  pthread_setname_np(pthread_self(), name);
#endif
}

}  // namespace ml2rec
