// Magic Leap C API calls the core needs, loaded at run time so the library has no link-time
// dependency on the ML SDK: MLTime conversion and the RGB camera's pose at a frame's time.
#pragma once

#include <cstdint>
#include <mutex>
#include <string>

#include "xr_reader.h"

namespace ml2rec {

class MlPerception {
 public:
  static MlPerception& get();

  // Loads the library and starts the trackers, so the first frame's callback does not have to.
  void prepare();
  // MLTime -> CLOCK_MONOTONIC ns, or 0 when the conversion is unavailable.
  int64_t mlTimeToMonotonicNs(int64_t mlTime);
  // The RGB camera pose at mlTime in ML's world frame. False if unavailable.
  bool rgbCameraPose(int64_t mlTime, Vec3f* position, Quatf* orientation);
  // Human-readable state for logs and probe reports.
  std::string status();

 private:
  MlPerception() = default;
  void load();
  bool startTrackers();

  std::mutex mutex_;
  bool loaded_ = false;
  void* lib_ = nullptr;
  void* convertTime_ = nullptr;
  void* headCreate_ = nullptr;
  void* cvCreate_ = nullptr;
  void* framePose_ = nullptr;
  uint64_t head_ = 0;
  uint64_t cv_ = 0;
  int32_t headResult_ = -1;
  int32_t cvResult_ = -1;
  int32_t lastPoseResult_ = -1;
  int64_t nextTrackerAttemptNs_ = 0;
};

}  // namespace ml2rec
