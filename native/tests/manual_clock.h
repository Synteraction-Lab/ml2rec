// The test build's clock. It is the real one until a test makes a ManualClock: from then on time
// stands still until the test advances it, and the core's timed waits (StopEvent) wait on it.
#pragma once

#include <cstdint>

namespace ml2rec {

class ManualClock {
 public:
  ManualClock();
  ~ManualClock();

  // Waits until this many core threads are in a timed wait. Call it once the core has started its
  // threads: a thread takes part from its first wait on.
  void waitForSleepers(int count);

  // Moves the time on. Every thread whose wait ends on the way wakes at its own moment and runs until
  // it waits again or exits, before time moves further.
  void advanceNs(int64_t ns);
  void advanceMs(int64_t ms) { advanceNs(ms * 1000000); }

  // The device sleeps this long: CLOCK_BOOTTIME and CLOCK_REALTIME move on, CLOCK_MONOTONIC and the
  // core's waits do not.
  void suspendNs(int64_t ns);

  // The next timed wait of the thread with this name (nameThread) throws once it ends, as if the
  // thread had failed.
  void failThread(const char* name);
};

}  // namespace ml2rec
