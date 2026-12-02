// A fake OpenXR runtime for host tests: just enough of the API for XrReader, with a gaze that
// sweeps sideways and a head that turns slowly. XrTime is CLOCK_MONOTONIC + gXrOffsetNs.
//
// Time comes from the core's clock, so a test's ManualClock drives the runtime too.
//
// The eye tracker behaves like ML2's: it keeps only its latest 60 Hz sample, which becomes
// available kTrackerLatencyNs after it was taken, and each call reports that sample's time with a
// microsecond of jitter.
#pragma once

#include <time.h>

#include <atomic>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <thread>

#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <XR_ML_eye_tracker.h>

#include "ml2rec/ml2rec.h"

namespace fake_xr {

constexpr int64_t kXrOffsetNs = 5000000000LL;
// ML2's is 0: its XrTime is CLOCK_MONOTONIC.
inline std::atomic<int64_t> gXrOffsetNs{kXrOffsetNs};
constexpr int64_t kTrackerPeriodNs = 16666667;
constexpr int64_t kTrackerLatencyNs = 50000000;
inline XrTime gDisplayTime = 0;
inline std::atomic<int64_t> gTrackerCalls{0};
// The static data fails this many times before it succeeds, like a tracker still starting up.
inline std::atomic<int> gStaticDataFailures{0};
// Creating the tracker fails, as it does when the eye-tracking permission is denied.
inline std::atomic<bool> gEyeTrackerDenied{false};
inline std::atomic<int> gEyeTrackersCreated{0};
inline std::atomic<int> gEyeTrackersDestroyed{0};
// The tracker runs but has no sample yet: its times are 0.
inline std::atomic<bool> gNoSampleTime{false};
// The next sample arrives between the gaze in the head's space and the gaze in the app space.
inline std::atomic<bool> gSampleArrivesBetweenCalls{false};
// Every third read of every pose, and of the gaze behaviour, gives a sample this many periods old.
inline std::atomic<int> gEveryThirdReadIsOld{0};
inline std::atomic<int> gEveryThirdBehaviorIsOld{0};
inline std::atomic<int> gReads{0};
inline std::atomic<int> gBehaviorReads{0};
constexpr uintptr_t kViewSpace = 0x51;
// Calls made with a destroyed instance.
inline std::atomic<bool> gInstanceAlive{true};
inline std::atomic<int> gCallsAfterDestroy{0};
// Calls made on the thread of a ForbidCalls.
inline std::atomic<std::thread::id> gForbiddenThread{};
inline std::atomic<int> gForbiddenCalls{0};
inline void countCall() {
  if (!gInstanceAlive) ++gCallsAfterDestroy;
  if (gForbiddenThread.load() == std::this_thread::get_id()) ++gForbiddenCalls;
}
// While in scope, the runtime must not be called on this thread.
struct ForbidCalls {
  ForbidCalls() {
    gForbiddenCalls = 0;
    gForbiddenThread = std::this_thread::get_id();
  }
  ~ForbidCalls() { gForbiddenThread = std::thread::id(); }
};

// Samples become available up to this much later, differently for each, as on the headset.
inline std::atomic<int64_t> gTrackerJitterNs{0};
// Gaze behaviour appears this much after the gaze of the same time.
inline std::atomic<int64_t> gBehaviorExtraNs{0};
// Every 50th gaze behaviour appears this much later than the others.
inline std::atomic<int64_t> gBehaviorLateNs{0};

// The time of the latest tracker sample available now, as this call reports it.
inline XrTime trackerSampleTime(int64_t extraNs = 0, int64_t lateNs = 0) {
  const int64_t now = ml2rec_clock_monotonic_ns() - kTrackerLatencyNs - extraNs;
  int64_t index = now / kTrackerPeriodNs;
  while (gTrackerJitterNs > 0 && now - index * kTrackerPeriodNs < index * 7919 % 11 * gTrackerJitterNs / 10) {
    --index;
  }
  if (index % 50 == 0 && now - index * kTrackerPeriodNs < lateNs) --index;
  return index * kTrackerPeriodNs + gXrOffsetNs + (gTrackerCalls++ % 2) * 1000;
}

inline XrQuaternionf yaw(float rad) { return {0, std::sin(rad / 2), 0, std::cos(rad / 2)}; }
inline float gazeYaw(XrTime t) { return 0.3f * std::sin(static_cast<float>(t) * 1e-9f); }
inline float headYaw(XrTime t) { return 0.1f * static_cast<float>(t) * 1e-9f; }

inline XrResult XRAPI_CALL createReferenceSpace(XrSession, const XrReferenceSpaceCreateInfo*,
                                                XrSpace* out) {
  countCall();
  *out = reinterpret_cast<XrSpace>(kViewSpace);
  return XR_SUCCESS;
}

inline std::atomic<int> gLocateCalls{0};
inline std::atomic<bool> gLocateThrows{false};
inline std::atomic<bool> gConvertThrows{false};
inline XrResult XRAPI_CALL locateSpace(XrSpace, XrSpace, XrTime t, XrSpaceLocation* loc) {
  countCall();
  ++gLocateCalls;
  if (gLocateThrows) throw std::runtime_error("locate");
  loc->locationFlags = XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_POSITION_VALID_BIT |
                       XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT | XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
  loc->pose.orientation = yaw(headYaw(t));
  loc->pose.position = {0, 1.6f, 0};
  if (loc->next != nullptr) {
    auto* v = static_cast<XrSpaceVelocity*>(loc->next);
    v->velocityFlags = XR_SPACE_VELOCITY_ANGULAR_VALID_BIT;
    v->angularVelocity = {0, 0.1f, 0};
    v->linearVelocity = {0, 0, 0};
  }
  return XR_SUCCESS;
}

inline XrResult XRAPI_CALL timeToTimespec(XrInstance, XrTime t, timespec* ts) {
  countCall();
  const int64_t ns = t - gXrOffsetNs;
  ts->tv_sec = ns / 1000000000LL;
  ts->tv_nsec = ns % 1000000000LL;
  return XR_SUCCESS;
}

// The sampler makes this call once per wake.
inline std::atomic<int> gTimespecToTimeCalls{0};
inline XrResult XRAPI_CALL timespecToTime(XrInstance, const timespec* ts, XrTime* t) {
  if (gConvertThrows) throw std::runtime_error("convert");
  countCall();
  ++gTimespecToTimeCalls;
  *t = static_cast<int64_t>(ts->tv_sec) * 1000000000LL + ts->tv_nsec + gXrOffsetNs;
  return XR_SUCCESS;
}

inline XrResult XRAPI_CALL createEyeTracker(XrSession, const XrEyeTrackerCreateInfoML*,
                                            XrEyeTrackerML* out) {
  countCall();
  if (gEyeTrackerDenied) {
    return XR_ERROR_PERMISSION_INSUFFICIENT;
  }
  ++gEyeTrackersCreated;
  *out = reinterpret_cast<XrEyeTrackerML>(0xE7E);
  return XR_SUCCESS;
}

inline XrResult XRAPI_CALL destroyEyeTracker(XrEyeTrackerML) {
  countCall();
  ++gEyeTrackersDestroyed;
  return XR_SUCCESS;
}

inline XrResult XRAPI_CALL staticData(XrEyeTrackerML, const XrEyeTrackerStaticDataGetInfoML*,
                                      XrEyeTrackerStaticDataML* d) {
  countCall();
  if (gStaticDataFailures > 0) {
    --gStaticDataFailures;
    return XR_ERROR_RUNTIME_FAILURE;
  }
  d->eyeWidthMax = 0.03f;
  d->eyeHeightMax = 0.02f;
  return XR_SUCCESS;
}

// The eyes' openness and pupils are not valid, while the gaze is.
inline std::atomic<bool> gEyeDataInvalid{false};

inline XrResult XRAPI_CALL geometric(XrEyeTrackerML, const XrEyeTrackerGeometricDataGetInfoML*,
                                     uint32_t cap, uint32_t* count, XrEyeTrackerGeometricDataML* d) {
  countCall();
  *count = 2;
  for (uint32_t i = 0; i < cap && i < 2; ++i) {
    d[i].eye = i == 0 ? XR_EYE_LEFT_ML : XR_EYE_RIGHT_ML;
    d[i].time = trackerSampleTime();
    d[i].valid = gEyeDataInvalid ? XR_FALSE : XR_TRUE;
    d[i].eyeOpenness = 0.9f;
    d[i].eyeInSkullPosition = {0.1f, -0.1f};
  }
  return XR_SUCCESS;
}

inline XrResult XRAPI_CALL pupil(XrEyeTrackerML, const XrEyeTrackerPupilDataGetInfoML*,
                                 uint32_t cap, uint32_t* count, XrEyeTrackerPupilDataML* d) {
  countCall();
  *count = 2;
  for (uint32_t i = 0; i < cap && i < 2; ++i) {
    d[i].eye = i == 0 ? XR_EYE_LEFT_ML : XR_EYE_RIGHT_ML;
    d[i].time = trackerSampleTime();
    d[i].valid = gEyeDataInvalid ? XR_FALSE : XR_TRUE;
    d[i].pupilDiameter = 0.004f;
  }
  return XR_SUCCESS;
}

inline XrResult XRAPI_CALL behavior(XrEyeTrackerML, const XrEyeTrackerGazeBehaviorGetInfoML*,
                                    XrEyeTrackerGazeBehaviorML* b) {
  countCall();
  b->time = trackerSampleTime(gBehaviorExtraNs, gBehaviorLateNs);
  if (gEveryThirdBehaviorIsOld > 0 && ++gBehaviorReads % 3 == 0) {
    b->time -= gEveryThirdBehaviorIsOld * kTrackerPeriodNs;
  }
  b->valid = XR_TRUE;
  b->gazeBehaviourType = XR_EYE_TRACKER_GAZE_BEHAVIOR_TYPE_FIXATION_ML;
  b->onsetTime = b->time - 80000000;
  b->duration = 80000000;
  return XR_SUCCESS;
}

inline XrResult XRAPI_CALL poses(XrEyeTrackerML, const XrEyeTrackerPosesGetInfoML* info,
                                 XrEyeTrackerPosesML* out) {
  countCall();
  XrTime sampleTime = gNoSampleTime ? 0 : trackerSampleTime();
  // The call for every pose can give an older sample than the one for the gaze alone, just before it.
  if (gEveryThirdReadIsOld > 0 && (info->poseFlags & XR_EYE_TRACKER_POSE_LEFT_BIT_ML) != 0 &&
      ++gReads % 3 == 0) {
    sampleTime -= gEveryThirdReadIsOld * kTrackerPeriodNs;
  }
  if (gSampleArrivesBetweenCalls && reinterpret_cast<uintptr_t>(info->baseSpace) != kViewSpace) {
    sampleTime += kTrackerPeriodNs;
  }
  const float offsets[4] = {0, -0.032f, 0.032f, 0};
  for (int i = 0; i < 4; ++i) {
    XrEyeTrackerPoseML& p = out->pose[i];
    p.valid = XR_TRUE;
    p.time = sampleTime;
    p.confidence = XR_EYE_TRACKER_CONFIDENCE_HIGH_ML;
    p.pose.orientation = yaw(gazeYaw(sampleTime));
    p.pose.position = {offsets[i], 0, i == 3 ? -1.0f : 0.0f};
  }
  return XR_SUCCESS;
}

inline XrResult XRAPI_CALL waitFrame(XrSession, const XrFrameWaitInfo*, XrFrameState* state) {
  state->predictedDisplayTime = gDisplayTime;
  return XR_SUCCESS;
}

inline std::atomic<int> gFramesEnded{0};
inline XrResult XRAPI_CALL endFrame(XrSession, const XrFrameEndInfo*) {
  ++gFramesEnded;
  return XR_SUCCESS;
}

// Events wait until the app polls them. Once enabled, the runtime reports the state there is.
inline std::atomic<int> gCalibrationEnabled{0};
inline std::atomic<int> gFit{0}, gCalibration{0};
inline std::atomic<bool> gFitPending{false}, gCalibrationPending{false};
inline XrResult XRAPI_CALL enableCalibrationEvents(XrInstance, const XrUserCalibrationEnableEventsInfoML* info) {
  gCalibrationEnabled += info->enabled == XR_TRUE;
  return XR_SUCCESS;
}
inline XrResult XRAPI_CALL pollEvent(XrInstance, XrEventDataBuffer* event) {
  if (gFitPending.exchange(false)) {
    auto* e = reinterpret_cast<XrEventDataHeadsetFitChangedML*>(event);
    *e = {XR_TYPE_EVENT_DATA_HEADSET_FIT_CHANGED_ML};
    e->status = static_cast<XrHeadsetFitStatusML>(gFit.load());
    return XR_SUCCESS;
  }
  if (gCalibrationPending.exchange(false)) {
    auto* e = reinterpret_cast<XrEventDataEyeCalibrationChangedML*>(event);
    *e = {XR_TYPE_EVENT_DATA_EYE_CALIBRATION_CHANGED_ML};
    e->status = static_cast<XrEyeCalibrationStatusML>(gCalibration.load());
    return XR_SUCCESS;
  }
  return XR_EVENT_UNAVAILABLE;
}

inline XrResult XRAPI_CALL getInstanceProcAddr(XrInstance, const char* name,
                                               PFN_xrVoidFunction* f) {
  struct Entry {
    const char* name;
    PFN_xrVoidFunction fn;
  };
  static const Entry kEntries[] = {
      {"xrCreateReferenceSpace", reinterpret_cast<PFN_xrVoidFunction>(&createReferenceSpace)},
      {"xrLocateSpace", reinterpret_cast<PFN_xrVoidFunction>(&locateSpace)},
      {"xrConvertTimeToTimespecTimeKHR", reinterpret_cast<PFN_xrVoidFunction>(&timeToTimespec)},
      {"xrConvertTimespecTimeToTimeKHR", reinterpret_cast<PFN_xrVoidFunction>(&timespecToTime)},
      {"xrCreateEyeTrackerML", reinterpret_cast<PFN_xrVoidFunction>(&createEyeTracker)},
      {"xrDestroyEyeTrackerML", reinterpret_cast<PFN_xrVoidFunction>(&destroyEyeTracker)},
      {"xrGetEyeTrackerStaticDataML", reinterpret_cast<PFN_xrVoidFunction>(&staticData)},
      {"xrGetEyeTrackerGeometricDataML", reinterpret_cast<PFN_xrVoidFunction>(&geometric)},
      {"xrGetEyeTrackerPupilDataML", reinterpret_cast<PFN_xrVoidFunction>(&pupil)},
      {"xrGetEyeTrackerGazeBehaviorML", reinterpret_cast<PFN_xrVoidFunction>(&behavior)},
      {"xrGetEyeTrackerPosesML", reinterpret_cast<PFN_xrVoidFunction>(&poses)},
      {"xrWaitFrame", reinterpret_cast<PFN_xrVoidFunction>(&waitFrame)},
      {"xrEndFrame", reinterpret_cast<PFN_xrVoidFunction>(&endFrame)},
      {"xrPollEvent", reinterpret_cast<PFN_xrVoidFunction>(&pollEvent)},
      {"xrEnableUserCalibrationEventsML", reinterpret_cast<PFN_xrVoidFunction>(&enableCalibrationEvents)},
  };
  for (const Entry& e : kEntries) {
    if (std::strcmp(e.name, name) == 0) {
      *f = e.fn;
      return XR_SUCCESS;
    }
  }
  *f = nullptr;
  return XR_ERROR_FUNCTION_UNSUPPORTED;
}

inline void setHandles(uint64_t session, uint64_t appSpace = 0x3) {
  const ml2rec_xr_handles handles{0x1, session, appSpace, 0};
  ml2rec_xr_set_handles(&handles);
}

// One frame of the app: the runtime predicts that it is displayed at the time given.
inline void waitForFrame(PFN_xrWaitFrame waitFrame, int64_t displayTNs) {
  gDisplayTime = displayTNs + gXrOffsetNs;
  XrFrameState state{XR_TYPE_FRAME_STATE};
  waitFrame(nullptr, nullptr, &state);
}

inline PFN_xrEndFrame gHookedEndFrame = nullptr;
inline PFN_xrPollEvent gHookedPollEvent = nullptr;
constexpr float kHalfEyeDistanceM = 0.032f;

// The app submits two views for a display time, as it rendered them.
inline void endFrame(int64_t displayTNs, uint64_t space = 0x3) {
  XrCompositionLayerProjectionView views[2]{};
  for (int i = 0; i < 2; ++i) {
    views[i].type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
    views[i].pose.orientation = yaw(headYaw(displayTNs + gXrOffsetNs));
    views[i].pose.position = {i == 0 ? -kHalfEyeDistanceM : kHalfEyeDistanceM, 1.6f, 0};
    views[i].fov = {-0.6f, 0.5f, 0.4f, -0.3f};
  }
  XrCompositionLayerProjection layer{};
  layer.type = XR_TYPE_COMPOSITION_LAYER_PROJECTION;
  layer.space = reinterpret_cast<XrSpace>(space);
  layer.viewCount = 2;
  layer.views = views;
  const auto* base = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&layer);
  XrFrameEndInfo info{};
  info.type = XR_TYPE_FRAME_END_INFO;
  info.displayTime = displayTNs + gXrOffsetNs;
  info.layerCount = 1;
  info.layers = &base;
  gHookedEndFrame(nullptr, &info);
}

// The app polls until there is no event.
inline void poll() {
  XrEventDataBuffer event{XR_TYPE_EVENT_DATA_BUFFER};
  while (gHookedPollEvent(nullptr, &event) == XR_SUCCESS) event = {XR_TYPE_EVENT_DATA_BUFFER};
}
// The fit or the calibration changes, and the app polls that.
inline void changeFit(XrHeadsetFitStatusML fit) {
  gFit = fit;
  gFitPending = true;
  poll();
}
inline void changeCalibration(XrEyeCalibrationStatusML calibration) {
  gCalibration = calibration;
  gCalibrationPending = true;
  poll();
}

// Hooks the fake runtime through ml2rec, as the C# feature does, and hands over the handles.
// Returns the hooked xrWaitFrame, which a test calls once per frame.
inline PFN_xrWaitFrame install() {
  auto hooked = reinterpret_cast<PFN_xrGetInstanceProcAddr>(
      ml2rec_xr_hook_get_instance_proc_addr(reinterpret_cast<void*>(&getInstanceProcAddr)));
  PFN_xrVoidFunction wait = nullptr;
  hooked(reinterpret_cast<XrInstance>(0x1), "xrWaitFrame", &wait);
  PFN_xrVoidFunction end = nullptr;
  hooked(reinterpret_cast<XrInstance>(0x1), "xrEndFrame", &end);
  gHookedEndFrame = reinterpret_cast<PFN_xrEndFrame>(end);
  PFN_xrVoidFunction pollFunction = nullptr;
  hooked(reinterpret_cast<XrInstance>(0x1), "xrPollEvent", &pollFunction);
  gHookedPollEvent = reinterpret_cast<PFN_xrPollEvent>(pollFunction);
  setHandles(0x2);
  return reinterpret_cast<PFN_xrWaitFrame>(wait);
}

}  // namespace fake_xr
