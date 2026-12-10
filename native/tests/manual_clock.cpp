#include "manual_clock.h"

#include <pthread.h>
#include <time.h>

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>

#include "clock.h"
#include "stop_event.h"

namespace ml2rec {
namespace {

constexpr int64_t kStartNs = 1000000000000LL;
constexpr int64_t kRealtimeOffsetNs = 1700000000000000000LL;

struct Sleeper {
  const StopEvent* event = nullptr;
  int64_t deadlineNs = 0;
  bool awake = false;
};

struct State {
  std::mutex mutex;
  std::condition_variable changed;
  bool manual = false;
  int64_t nowNs = kStartNs;
  int64_t suspendedNs = 0;  // added to the clocks that go on while the device sleeps
  std::set<Sleeper*> sleepers;
  int running = 0;  // threads that have waited before and are not waiting now
  std::string failing;  // the name of a thread whose wait throws
};

State& state() {
  static State* s = new State;  // outlives every thread
  return *s;
}

// This thread's part in State::running.
struct ThreadPart {
  bool running = false;
  void setRunning(bool value) {
    if (value != running) {
      state().running += value ? 1 : -1;
      running = value;
    }
  }
  ~ThreadPart() {
    std::lock_guard<std::mutex> lock(state().mutex);
    setRunning(false);
    state().changed.notify_all();
  }
};
thread_local ThreadPart gThisThread;

int64_t readClock(clockid_t id) {
  timespec ts{};
  clock_gettime(id, &ts);
  return timespecToNs(ts);
}

template <typename Predicate>
void waitOrAbort(std::unique_lock<std::mutex>& lock, const char* what, Predicate done) {
  if (!state().changed.wait_for(lock, std::chrono::seconds(20), done)) {
    std::fprintf(stderr, "ManualClock: timed out waiting for %s\n", what);
    std::abort();
  }
}

template <typename IsSet>
bool waitRealNs(std::unique_lock<std::mutex>& lock, int64_t ns, IsSet isSet) {
  // Clamp huge caller timeouts so steady_clock::now() + duration cannot overflow signed int64_t.
  constexpr int64_t kMaxWaitNs = 3600LL * 1000000000LL;
  const int64_t clamped = ns > kMaxWaitNs ? kMaxWaitNs : (ns < 0 ? 0 : ns);
  state().changed.wait_for(lock, std::chrono::nanoseconds(clamped), isSet);
  return isSet();
}

// Sleeps on the manual clock until the deadline, set() or the end of the ManualClock.
template <typename IsSet>
bool sleepUntil(std::unique_lock<std::mutex>& lock, const StopEvent* event, int64_t deadlineNs,
                IsSet isSet) {
  State& s = state();
  Sleeper me;
  me.event = event;
  me.deadlineNs = deadlineNs;
  s.sleepers.insert(&me);
  gThisThread.setRunning(false);
  s.changed.notify_all();
  s.changed.wait(lock, [&] { return isSet() || me.awake || !s.manual; });
  s.sleepers.erase(&me);
  if (!me.awake) {
    gThisThread.setRunning(true);
  } else {
    gThisThread.running = true;  // counted by whoever woke it
  }
  char name[64] = {};
  pthread_getname_np(pthread_self(), name, sizeof(name));
  if (!s.failing.empty() && s.failing == name) {
    s.failing.clear();
    throw std::runtime_error("a failure the test asked for");
  }
  return isSet();
}

}  // namespace

int64_t monotonicNs() {
  std::lock_guard<std::mutex> lock(state().mutex);
  return state().manual ? state().nowNs : readClock(CLOCK_MONOTONIC);
}

int64_t boottimeNs() {
  std::lock_guard<std::mutex> lock(state().mutex);
  return state().manual ? state().nowNs + state().suspendedNs : readClock(CLOCK_MONOTONIC);
}

int64_t realtimeNs() {
  std::lock_guard<std::mutex> lock(state().mutex);
  return state().manual ? state().nowNs + state().suspendedNs + kRealtimeOffsetNs
                        : readClock(CLOCK_REALTIME);
}

void StopEvent::set() {
  std::lock_guard<std::mutex> lock(state().mutex);
  set_ = true;
  for (Sleeper* sleeper : state().sleepers) {
    if (sleeper->event == this && !sleeper->awake) {  // runs from now on, as far as time goes
      sleeper->awake = true;
      ++state().running;
    }
  }
  state().changed.notify_all();
}

void StopEvent::reset() {
  std::lock_guard<std::mutex> lock(state().mutex);
  set_ = false;
}

bool StopEvent::waitForNs(int64_t ns) {
  State& s = state();
  std::unique_lock<std::mutex> lock(s.mutex);
  const auto isSet = [this] { return set_; };
  if (!s.manual) return waitRealNs(lock, ns, isSet);
  if (set_) return true;
  const int64_t deadlineNs = ns > std::numeric_limits<int64_t>::max() - s.nowNs
                                 ? std::numeric_limits<int64_t>::max()
                                 : s.nowNs + ns;
  return sleepUntil(lock, this, deadlineNs, isSet);
}

bool StopEvent::waitUntilNs(int64_t deadlineNs) {
  State& s = state();
  std::unique_lock<std::mutex> lock(s.mutex);
  const auto isSet = [this] { return set_; };
  if (!s.manual) {
    if (set_) return true;
    if (deadlineNs <= 0) return false;
    const int64_t remainingNs = deadlineNs - readClock(CLOCK_MONOTONIC);
    if (remainingNs <= 0) return false;
    return waitRealNs(lock, remainingNs, isSet);
  }
  if (set_) return true;
  if (deadlineNs <= s.nowNs) return false;
  return sleepUntil(lock, this, deadlineNs, isSet);
}

ManualClock::ManualClock() {
  std::lock_guard<std::mutex> lock(state().mutex);
  if (state().manual) {
    std::fprintf(stderr, "ManualClock: only one at a time\n");
    std::abort();
  }
  state().manual = true;
  state().nowNs = kStartNs;
  state().suspendedNs = 0;
}

ManualClock::~ManualClock() {
  std::lock_guard<std::mutex> lock(state().mutex);
  state().manual = false;
  state().changed.notify_all();
}

void ManualClock::waitForSleepers(int count) {
  std::unique_lock<std::mutex> lock(state().mutex);
  waitOrAbort(lock, "threads to wait",
              [count] { return static_cast<int>(state().sleepers.size()) >= count; });
}

void ManualClock::suspendNs(int64_t ns) {
  std::lock_guard<std::mutex> lock(state().mutex);
  state().suspendedNs += ns;
}

void ManualClock::failThread(const char* name) {
  std::lock_guard<std::mutex> lock(state().mutex);
  state().failing = name;
}

void ManualClock::advanceNs(int64_t ns) {
  State& s = state();
  std::unique_lock<std::mutex> lock(s.mutex);
  const int64_t target = s.nowNs + ns;
  while (true) {
    waitOrAbort(lock, "a running thread", [&s] { return s.running == 0; });
    int64_t next = target;
    for (const Sleeper* sleeper : s.sleepers) {
      if (sleeper->deadlineNs < next) next = sleeper->deadlineNs;
    }
    if (next > s.nowNs) s.nowNs = next;
    bool woke = false;
    for (Sleeper* sleeper : s.sleepers) {
      if (!sleeper->awake && sleeper->deadlineNs <= s.nowNs) {
        sleeper->awake = true;
        ++s.running;
        woke = true;
      }
    }
    if (!woke && s.nowNs >= target) {
      return;
    }
    s.changed.notify_all();
  }
}

}  // namespace ml2rec
