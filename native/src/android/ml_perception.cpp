#include "ml_perception.h"

#include <dlfcn.h>
#include <time.h>

#include "logging.h"
#include "video_platform.h"
#include "clock.h"

namespace ml2rec {
namespace {

// Mirrors of the ML C SDK types we use (ml_types.h, ml_cv_camera.h).
using MLResult = int32_t;
using MLHandle = uint64_t;
struct MLQuaternionf {
  float x, y, z, w;
};
struct MLVec3f {
  float x, y, z;
};
struct MLTransform {
  MLQuaternionf rotation;
  MLVec3f position;
};
constexpr int32_t kMLCVCameraID_ColorCamera = 0;

using ConvertFn = MLResult (*)(int64_t, timespec*);
using CreateFn = MLResult (*)(MLHandle*);
using FramePoseFn = MLResult (*)(MLHandle, MLHandle, int32_t, int64_t, MLTransform*);

}  // namespace

MlPerception& MlPerception::get() {
  static MlPerception instance;
  return instance;
}

void MlPerception::load() {
  if (loaded_) {
    return;
  }
  loaded_ = true;
  lib_ = dlopen("libperception.magicleap.so", RTLD_NOW | RTLD_LOCAL);
  if (lib_ == nullptr) {
    LOGW("libperception.magicleap.so: %s", dlerror());
    return;
  }
  convertTime_ = dlsym(lib_, "MLTimeConvertMLTimeToSystemTime");
  headCreate_ = dlsym(lib_, "MLHeadTrackingCreate");
  cvCreate_ = dlsym(lib_, "MLCVCameraTrackingCreate");
  framePose_ = dlsym(lib_, "MLCVCameraGetFramePose");
}

int64_t MlPerception::mlTimeToMonotonicNs(int64_t mlTime) {
  std::lock_guard<std::mutex> lock(mutex_);
  load();
  if (convertTime_ == nullptr || mlTime <= 0) {
    return 0;
  }
  timespec ts{};
  if (reinterpret_cast<ConvertFn>(convertTime_)(mlTime, &ts) != 0) {
    return 0;
  }
  return timespecToNs(ts);
}

void MlPerception::prepare() {
  std::lock_guard<std::mutex> lock(mutex_);
  load();
  startTrackers();
}

bool MlPerception::startTrackers() {
  if (framePose_ == nullptr || headCreate_ == nullptr || cvCreate_ == nullptr) {
    return false;
  }
  // Trackers can fail to start until permissions are granted; retry once a second.
  if ((head_ == 0 || cv_ == 0) && monotonicNs() >= nextTrackerAttemptNs_) {
    nextTrackerAttemptNs_ = monotonicNs() + 1000000000LL;
    if (head_ == 0) {
      if (reinterpret_cast<CreateFn>(headCreate_)(&head_) != 0) head_ = 0;
    }
    if (cv_ == 0) {
      if (reinterpret_cast<CreateFn>(cvCreate_)(&cv_) != 0) cv_ = 0;
    }
  }
  return head_ != 0 && cv_ != 0;
}

bool MlPerception::rgbCameraPose(int64_t mlTime, Vec3f* position, Quatf* orientation) {
  std::lock_guard<std::mutex> lock(mutex_);
  load();
  if (!startTrackers()) {
    return false;
  }
  MLTransform t{};
  if (reinterpret_cast<FramePoseFn>(framePose_)(cv_, head_, kMLCVCameraID_ColorCamera, mlTime,
                                                &t) != 0) {
    return false;
  }
  *position = {t.position.x, t.position.y, t.position.z};
  *orientation = {t.rotation.x, t.rotation.y, t.rotation.z, t.rotation.w};
  return true;
}

void prepareMlPerception() { MlPerception::get().prepare(); }
int64_t mlTimeToMonotonicNs(int64_t mlTime) {
  return MlPerception::get().mlTimeToMonotonicNs(mlTime);
}
bool rgbCameraPose(int64_t mlTime, Vec3f* position, Quatf* orientation) {
  return MlPerception::get().rgbCameraPose(mlTime, position, orientation);
}

}  // namespace ml2rec
