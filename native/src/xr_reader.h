// Reads the eye tracker and head pose straight from the OpenXR runtime, with no allocation.
// The C# OpenXRFeature hands over the runtime's xrGetInstanceProcAddr and its handles.
#pragma once

#include <atomic>
#include <cstdint>
#include <limits>
#include <mutex>
#include <shared_mutex>

#include "spsc_queue.h"

namespace ml2rec {

struct Vec3f {
  float x = 0, y = 0, z = 0;
};
struct Quatf {
  float x = 0, y = 0, z = 0, w = 1;
};

struct Pose {
  Vec3f position;
  Quatf orientation;
  // All NaN.
  static constexpr Pose unknown() {
    constexpr float nan = std::numeric_limits<float>::quiet_NaN();
    return {{nan, nan, nan}, {nan, nan, nan, nan}};
  }
};

// The pose's -Z axis: OpenXR looks down it.
inline Vec3f forward(const Quatf& q) {
  return {-(2 * (q.x * q.z + q.w * q.y)), -(2 * (q.y * q.z - q.w * q.x)),
          -(1 - 2 * (q.x * q.x + q.y * q.y))};
}

struct XrPoseSample {
  bool valid = false;
  Vec3f position;
  Quatf orientation;
  int64_t xrTime = 0;
  int64_t tNs = 0;
  uint8_t confidence = 0;
};

// The runtime reports one tracker sample's time a few microseconds differently on each call, so
// times closer than this are the same sample.
constexpr int64_t kSameSampleNs = 1000000;

// One read of the eye tracker. Poses are in the OpenXR VIEW space (the head), right-handed.
struct XrEyeSample {
  int32_t posesResult = 0;
  int32_t geometricResult = 0;
  int32_t pupilResult = 0;
  XrPoseSample gaze, left, right, fixation;
  bool geometricValid[2] = {false, false};
  int64_t geometricTNs[2] = {0, 0};
  float openness[2] = {0, 0};
  float eyeInSkull[2][2] = {{0, 0}, {0, 0}};
  bool pupilValid[2] = {false, false};
  int64_t pupilTNs[2] = {0, 0};
  float pupilDiameter[2] = {0, 0};
  bool worldValid = false;
  Vec3f worldOrigin, worldDirection;
};

struct XrGazeBehaviorSample {
  int32_t result = 0;
  bool valid = false;
  int64_t xrTime = 0;
  int64_t tNs = 0;
  uint32_t type = 0;
  int64_t onsetTNs = 0;
  int64_t durationNs = 0;
  bool metaValid = false;
  float amplitude = 0, direction = 0, velocity = 0;
};

// Pose of the VIEW space in the app space.
struct XrHeadSample {
  int32_t result = 0;
  int64_t xrTime = 0;
  uint64_t locationFlags = 0;
  uint64_t velocityFlags = 0;
  Vec3f position;
  Quatf orientation;
  Vec3f linearVelocity, angularVelocity;
};

// The views the app submitted for one display time, from xrEndFrame.
struct XrRenderedSample {
  uint64_t generation = 0;
  int64_t displayXrTime = 0;
  int64_t submitTNs = 0;
  bool inAppSpace = false;
  uint32_t viewCount = 0;
  struct View {
    Vec3f position;
    Quatf orientation;
    float fov[4] = {0, 0, 0, 0};  // left, right, up, down, in radians
  } views[2];
};

// How the headset sits and how well the eyes are calibrated, as OpenXR numbers them; 0 is unknown.
struct XrUserState {
  int64_t tNs = 0;  // when the app polled the event
  uint8_t headsetFit = 0;
  uint8_t eyeCalibration = 0;
};

class XrReader {
 public:
  static XrReader& get();

  void* hookGetInstanceProcAddr(void* runtimeGetInstanceProcAddr);
  int setHandles(uint64_t instance, uint64_t session, uint64_t appSpace);

  // The latest predicted display time from xrWaitFrame, as XrTime and as t_ns; 0 if unknown.
  void predictedDisplayTime(int64_t* xrTime, int64_t* tNs) const;
  // Calls nothing in the runtime: the conversion is the one of the last monotonicNsToXrTime(). 0 if there
  // was none.
  int64_t cachedMonotonicNs(int64_t xrTime) const;
  // Returns 0 when no conversion is available.
  int64_t monotonicNsToXrTime(int64_t tNs);

  // Counts the OpenXR instances and sessions. Take it before the times a read uses: a read for a
  // generation that has passed gives nothing, and a sample from one is not written.
  uint64_t generation() const { return generation_.load(); }
  // Changes with the generation and whenever the app space is replaced: a pose located after it is
  // in another space. Never waits.
  uint64_t spaceEpoch() const { return spaceEpoch_.load(); }

  // The XrTime of the tracker's latest gaze sample, from one cheap call; 0 when there is none.
  int64_t latestGazeXrTime(uint64_t generation, int64_t xrTime);
  // Each returns false when OpenXR or the eye tracker is not ready yet.
  bool readEye(uint64_t generation, int64_t xrTime, XrEyeSample* out);
  bool readGazeBehavior(uint64_t generation, XrGazeBehaviorSample* out);
  bool readHead(uint64_t generation, int64_t xrTime, XrHeadSample* out);
  // The head's pose in the app space at a time on CLOCK_MONOTONIC; unknown unless it was tracked.
  Pose headPoseAt(int64_t tNs);
  enum class HeadLookup { kTracked, kUntracked, kSpaceChanged };
  // The same, in the app space of `spaceEpoch`. Unknown if the space has changed since.
  HeadLookup headPoseAt(int64_t tNs, uint64_t spaceEpoch, Pose* out);
  bool staticData(uint64_t generation, float* eyeWidthMax, float* eyeHeightMax);
  // The next read starts the tracker again.
  void releaseEyeTracker();

  // While on, the frames the app submits wait for nextRendered(). One stream at a time.
  void captureRendered(bool on);
  // False when none waits. One thread at a time.
  bool nextRendered(XrRenderedSample* out);
  // Frames that found no room, since the last call.
  uint64_t takeRenderedDrops() { return renderedDrops_.exchange(0); }

  // The state now. Every change from here on waits for nextUserState(). One stream at a time.
  XrUserState captureUserState();
  // False when none waits. One thread at a time.
  bool nextUserState(XrUserState* out) { return userStates_.pop(out); }
  // Changes that found no room, since the last call.
  uint64_t takeUserStateDrops() { return userStateDrops_.exchange(0); }

  bool capturesRendered() const { return captureRendered_; }

  // Called by the hooks. They never wait: the app calls the runtime there.
  void onHeadsetFit(uint8_t fit);
  void onEyeCalibration(uint8_t calibration);
  void onEndFrame(int64_t displayXrTime, uint64_t space, XrRenderedSample* sample);
  void onWaitFrame(int64_t predictedDisplayTime) { predictedDisplayTime_.store(predictedDisplayTime); }

 private:
  XrReader() = default;
  bool eyeTrackerReady();
  void pushUserState();
  // With handles_ held.
  int64_t toMonotonicNs(int64_t xrTime);
  int64_t toXrTime(int64_t tNs);
  bool readHeadLocked(int64_t xrTime, XrHeadSample* out);

  struct Impl;
  Impl* impl();

  // Shared while the runtime is called, exclusive while the handles change: no call is under way
  // when an instance or session goes away. Taken before eyeMutex_.
  std::shared_mutex handles_;
  // One thread at a time in the eye calls.
  std::mutex eyeMutex_;
  std::atomic<int64_t> predictedDisplayTime_{0};
  static constexpr int64_t kNoOffset = INT64_MIN;
  std::atomic<int64_t> xrMinusMonotonicNs_{kNoOffset};
  std::atomic<uint64_t> appSpace_{0};
  std::atomic<bool> captureRendered_{false};
  std::atomic<uint64_t> renderedDrops_{0};
  std::atomic<uint8_t> headsetFit_{0};
  std::atomic<uint8_t> eyeCalibration_{0};
  SpscQueue<XrUserState, 32> userStates_;
  std::atomic<uint64_t> userStateDrops_{0};
  SpscQueue<XrRenderedSample, 64> rendered_;
  std::atomic<uint64_t> generation_{0};  // changes while handles_ is held exclusively
  std::atomic<uint64_t> spaceEpoch_{0};  // the same
};

}  // namespace ml2rec
