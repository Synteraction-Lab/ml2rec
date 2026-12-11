// Host builds have no encoder, camera or sensors; only frames the caller encoded are accepted.
#include "ml_time.h"
#include "sensor_platform.h"
#include "device_status.h"
#include "video_platform.h"

namespace ml2rec {

DeviceStatus readDeviceStatus() { return {}; }
void setAndroidContext(void*, void*) {}

void holdSurface(void*) {}
void releaseSurface(void*) {}
std::unique_ptr<Encoder> createEncoder() { return nullptr; }
std::unique_ptr<Camera> createCamera(CameraListener&, const VideoConfig&) { return nullptr; }
std::unique_ptr<Camera> createFanoutCamera(CameraListener&, FrameReaderListener&,
                                           const VideoConfig&) {
  return nullptr;
}
std::unique_ptr<Camera> createFrameReader(FrameReaderListener&, const VideoConfig&) { return nullptr; }
void preloadMlPerception() {}
void prepareMlPerception() {}
int64_t mlTimeToMonotonicNs(int64_t) { return 0; }
bool rgbCameraPose(int64_t, Vec3f*, Quatf*) { return false; }
Pose mlHeadPose(int64_t) { return Pose::unknown(); }
std::vector<SensorInfo> listSensors() { return {}; }
std::unique_ptr<SensorQueues> createSensorQueues() { return nullptr; }

}  // namespace ml2rec
