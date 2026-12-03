#include "stream_factory.h"

#include "clock.h"
#include "imu.h"
#include "streams.h"
#include "video_stream.h"

namespace ml2rec {
namespace {

template <typename Stream>
std::unique_ptr<StreamBase> plain(ConfigPart&) {
  return std::make_unique<Stream>();
}

template <VideoKind kind>
std::unique_ptr<StreamBase> video(ConfigPart& part) {
  return std::make_unique<VideoStream>(VideoConfig::read(kind, part));
}

template <size_t sensor>
std::unique_ptr<StreamBase> imu(ConfigPart&) {
  return std::make_unique<ImuStream>(ImuStream::allowed()[sensor]);
}

std::unique_ptr<StreamBase> headPose(ConfigPart& part) {
  return std::make_unique<HeadPoseStream>(part.number("rate_hz", 1, 1000));
}

template <int64_t (*read)()>
std::unique_ptr<StreamBase> systemTime(const char* domain) {
  return std::make_unique<SystemTimeStream>(domain, read);
}

}  // namespace

const std::vector<StreamFactory>& streamFactories() {
  static const std::vector<StreamFactory> classes{
      {"rgb_cv", video<VideoKind::kRgbCv>},
      {"rgb_mr", video<VideoKind::kRgbMr>},
      {"eye_gaze", plain<EyeGazeStream>},
      {"gaze_behavior", plain<GazeBehaviorStream>},
      {"head_pose", headPose},
      {"rendered_pose", plain<RenderedPoseStream>},
      {"calibration", plain<CalibrationStream>},
      {"imu_left_accelerometer", imu<0>},
      {"imu_left_gyroscope", imu<1>},
      {"imu_right_accelerometer", imu<2>},
      {"imu_right_gyroscope", imu<3>},
      {"world_space", plain<WorldSpaceStream>},
      {"unity_frame", plain<UnityFrameStream>},
      {"time_BOOTTIME", [](ConfigPart&) { return systemTime<boottimeNs>("BOOTTIME"); }},
      {"time_REALTIME", [](ConfigPart&) { return systemTime<realtimeNs>("REALTIME"); }},
      {"time_UNITY_REALTIME", plain<UnityTimeStream>},
      {"time_XR_TIME", plain<XrTimeStream>},
      {"device_status", plain<DeviceStatusStream>},
      {"events", plain<EventStream>},
      {"stats", plain<StatsStream>},
  };
  return classes;
}

}  // namespace ml2rec
