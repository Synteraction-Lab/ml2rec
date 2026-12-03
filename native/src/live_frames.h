// The newest frames of the RGB camera, for the app, while the CV stream records (docs/design.md,
// decision 7). A reader on the main camera, which shares its sensor with CV, gives the pixels; the CV
// camera's capture result of the same sensor timestamp gives the time, the intrinsics and, looked up on
// a thread of their own, the poses. A frame is published once it has both.
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "fixed_queue.h"
#include "ml2rec/ml2rec.h"
#include "monotonic_condition.h"
#include "spsc_queue.h"
#include "video_platform.h"

namespace ml2rec {

// A few frames in memory allocated at construction. The image thread, the result thread and the app
// share one mutex, which is held for bookkeeping only, never while pixels are copied. A frame's
// pixels and its capture result are paired first; only then are its poses looked up, so a frame
// that is not copied costs no lookup.
class LiveFrameRing {
 public:
  // A capture result, and the `world` its poses are to be looked up in.
  struct Result {
    FrameMeta meta;
    uint64_t spaceEpoch = 0;
  };

  static constexpr size_t kSlots = 4;
  // Leases one app may hold of one frame.
  static constexpr size_t kLeasesPerSlot = 16;

  // Every `intervalFrames`-th image is copied.
  LiveFrameRing(uint32_t width, uint32_t height, uint32_t intervalFrames);

  // The image thread. Copies the image into a slot that the app does not hold; with none free it is
  // skipped and counted. An image of another size is ignored. True if it was paired with its
  // result: takePair() then gives it.
  bool offerImage(const ml2rec_image_frame& image, int64_t arrivalTNs);
  // The result thread, in capture order: what is known of the frame with this raw time (rawTimeNs).
  void addResult(const Result& result);
  // The result thread: the oldest frame that has its pixels and its result, for its poses to be
  // looked up. False if there is none.
  bool takePair(size_t* slot, Result* result);
  // The result thread: publishes a frame takePair() gave, with its poses; one older than the newest
  // is dropped.
  void publishPair(size_t slot, const ml2rec_live_frame& meta);

  // Any thread. Leases the newest published frame, with a lease of its own. ML2REC_ERR_STATE if there
  // is none yet, or the newest is held kLeasesPerSlot times.
  int acquire(ml2rec_live_frame* out);
  // ML2REC_ERR_INVALID_ARG for a lease that is not held.
  int release(uint64_t lease);
  ml2rec_live_frame_stats stats() const;

 private:
  // kAwaiting: pixels, no result yet. kPaired: both, the poses not looked up yet; kPosing: being
  // looked up.
  enum class State { kFree, kWriting, kAwaiting, kPaired, kPosing, kReady };
  struct Slot {
    std::vector<uint8_t> pixels;
    State state = State::kFree;
    uint32_t holds = 0;  // leases held, the first of `leases`
    std::array<uint64_t, kLeasesPerSlot> leases{};
    uint64_t sequence = 0;  // of its last publication
    ml2rec_live_frame frame{};
    Result result;  // kPaired and kPosing
  };

  // Holds mutex_. A slot to copy into, or -1.
  int pickSlot();
  // Holds mutex_. Makes a slot whose pixels, result and poses are there the newest frame.
  void publish(size_t slot, const ml2rec_live_frame& meta);
  // Holds mutex_. The slot has its pixels; the result is its.
  void pair(size_t slot, const Result& result);

  const uint32_t width_, height_, intervalFrames_;
  uint64_t offered_ = 0;  // image thread only
  mutable std::mutex mutex_;
  std::vector<Slot> slots_;
  FixedQueue<Result, 16> results_;  // waiting for their pixels, oldest first
  int latest_ = -1;
  int64_t latestRawNs_ = INT64_MIN;
  uint64_t sequence_ = 0;
  uint64_t nextLease_ = 1;
  ml2rec_live_frame_stats stats_{};
};

// The ring, the reader that fills it and the thread that looks up the frames' poses. Exists only when
// live frames are asked for; the ring outlives the recording, for the leases the app still holds.
class LiveFrames : private FrameReaderListener {
 public:
  explicit LiveFrames(const VideoConfig& config);
  ~LiveFrames() override;

  // Starts its lookup thread. Then the CV camera's rig opens a reader that tells imageListener().
  void start();
  FrameReaderListener& imageListener() { return *this; }
  // The reader broke or did not open, and has given no image since. Any thread.
  bool readerFailed() const { return readerFailed_; }
  // Ends its lookup thread, once the CV camera is closed and no image comes.
  void stop();

  // The CV camera's capture result, on its callback thread: never waits.
  void captured(const FrameMeta& meta, uint64_t spaceEpoch);

  LiveFrameRing& ring() { return ring_; }

 private:
  void onImage(const ml2rec_image_frame& image) override;
  void onReaderFailed() override;
  void wake();
  void run();

  LiveFrameRing ring_;
  // About a quarter of a second at 30 fps.
  SpscQueue<LiveFrameRing::Result, 8> requests_;
  std::mutex mutex_;
  MonotonicCondition requested_;  // with mutex_: a result, a pair, or the stop
  std::atomic<bool> paired_{false};  // the image thread paired a frame
  std::atomic<bool> stopping_{false};
  std::atomic<bool> readerFailed_{false};
  std::atomic<uint64_t> requestsLost_{0};
  std::thread thread_;
};

// The frame's metadata as the app gets it, with T_world_camera derived from the three poses.
ml2rec_live_frame liveFrameMeta(const FrameMeta& meta);

}  // namespace ml2rec
