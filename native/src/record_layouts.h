// VRS DataLayouts for every ml2rec stream.
#pragma once

#include <limits>
#include <string>

#include <vrs/DataLayout.h>
#include <vrs/DataLayoutConventions.h>
#include <vrs/DataPieces.h>

namespace ml2rec::layout {

namespace conv = vrs::datalayout_conventions;
constexpr float kNaNf = std::numeric_limits<float>::quiet_NaN();
constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

// ml2rec format v1. Field names say their units and frames: "head" is the OpenXR VIEW space,
// "world" is an OpenXR reference space of the core's own (the world_space stream says which),
// "app" is the app's OpenXR space, "mlworld" is Magic Leap's perception world. Image, codec and
// key-frame fields use VRS's own DataLayout conventions, which VRS's video handling relies on.
// Never change an existing field; add new ones and bump the layout's version. docs/format.md is
// the specification.

enum class CaptureTimeSource : uint8_t {
  kCaller = 0,            // given with the frame
  kCentreOfExposure = 1,  // Magic Leap's Camera2 vendor tag
  kSensorTimestamp = 2,   // Camera2's sensor timestamp, when the vendor tag is missing
};

struct ImageConfig : public vrs::AutoDataLayout {
  static constexpr uint32_t kVersion = 1;
  vrs::DataPieceString deviceType{"device_type"};
  vrs::DataPieceValue<uint32_t> camera2Id{"camera2_id"};
  vrs::DataPieceValue<double> nominalRateHz{"nominal_rate_hz"};
  vrs::DataPieceValue<conv::ImageSpecType> imageWidth{conv::kImageWidth};
  vrs::DataPieceValue<conv::ImageSpecType> imageHeight{conv::kImageHeight};
  vrs::DataPieceValue<conv::ImageSpecType> pixelFormat{conv::kImagePixelFormat};
  vrs::DataPieceString videoCodecName{conv::kImageCodecName};
  vrs::DataPieceString encoderName{"encoder_name"};
  vrs::DataPieceString captureSource{"capture_source"};
  // The encoder's target; 0 for frames the caller encoded without giving one.
  vrs::DataPieceValue<uint32_t> bitrateBps{"bitrate_bps"};
  vrs::DataPieceString description{"description"};
  vrs::AutoDataLayoutEnd end;
};

struct ImageData : public vrs::AutoDataLayout {
  static constexpr uint32_t kVersion = 2;
  vrs::DataPieceValue<int64_t> captureTimestampNs{"capture_timestamp_ns"};
  // What capture_timestamp_ns is: a CaptureTimeSource.
  vrs::DataPieceValue<uint8_t> captureTimeSource{"capture_time_source"};
  // The MLTime capture_timestamp_ns was converted from; 0 if it was not.
  vrs::DataPieceValue<int64_t> captureMlTimeNs{"capture_mltime_ns"};
  // The camera's own timestamp, described by the stream tag raw_time_clock.
  vrs::DataPieceValue<int64_t> rawCaptureTimestampNs{"raw_capture_timestamp_ns"};
  vrs::DataPieceValue<int64_t> arrivalTimestampNs{"arrival_timestamp_ns"};
  vrs::DataPieceValue<int64_t> writeTimestampNs{"write_timestamp_ns"};
  vrs::DataPieceValue<uint64_t> frameNumber{"frame_number"};
  vrs::DataPieceValue<double> exposureDurationS{"exposure_duration_s"};
  vrs::DataPieceValue<double> gain{"gain"};
  vrs::DataPieceValue<double> keyFrameTimestamp{conv::kImageKeyFrameTimeStamp};
  vrs::DataPieceValue<conv::ImageSpecType> keyFrameIndex{conv::kImageKeyFrameIndex};
  vrs::DataPieceValue<int64_t> encoderPtsUs{"encoder_pts_us"};
  vrs::DataPieceValue<vrs::Bool> intrinsicsValid{"intrinsics_valid"};
  vrs::DataPieceValue<vrs::Point2Df> intrinsicsImageSizePx{"intrinsics_image_size_px"};
  vrs::DataPieceValue<vrs::Point2Df> focalLengthPx{"focal_length_px"};
  vrs::DataPieceValue<vrs::Point2Df> principalPointPx{"principal_point_px"};
  vrs::DataPieceValue<float> fieldOfViewDeg{"field_of_view_deg"};
  vrs::DataPieceArray<float> distortionK1K2P1P2K3{"distortion_k1_k2_p1_p2_k3", 5};
  vrs::DataPieceValue<vrs::Bool> poseValid{"pose_valid"};
  vrs::DataPieceValue<vrs::Point3Df> tMlworldCameraTxyz{"T_mlworld_camera_txyz_m"};
  vrs::DataPieceValue<vrs::Point4Df> tMlworldCameraQxyzw{"T_mlworld_camera_qxyzw"};
  // The head at the exposure, in both worlds: what links them.
  vrs::DataPieceValue<vrs::Point3Df> tWorldHeadTxyz{"T_world_head_txyz_m"};
  vrs::DataPieceValue<vrs::Point4Df> tWorldHeadQxyzw{"T_world_head_qxyzw"};
  vrs::DataPieceValue<vrs::Point3Df> tMlworldHeadTxyz{"T_mlworld_head_txyz_m"};
  vrs::DataPieceValue<vrs::Point4Df> tMlworldHeadQxyzw{"T_mlworld_head_qxyzw"};
  vrs::AutoDataLayoutEnd end;
};

struct EyeGazeConfig : public vrs::AutoDataLayout {
  static constexpr uint32_t kVersion = 1;
  vrs::DataPieceString source{"source"};
  vrs::DataPieceValue<double> nominalRateHz{"nominal_rate_hz"};
  // NaN until the tracker reports it. If that is after the session started, a second
  // configuration record carries it: use the latest one.
  vrs::DataPieceValue<float> eyeWidthMax{"eye_width_max"};
  vrs::DataPieceValue<float> eyeHeightMax{"eye_height_max"};
  vrs::AutoDataLayoutEnd end;
};

// One eye. Directions are unit vectors; the pose's -Z axis, as OpenXR looks down -Z.
struct EyeSide : public vrs::DataLayoutStruct {
  DATA_LAYOUT_STRUCT(EyeSide)
  vrs::DataPieceValue<vrs::Bool> poseValid{"pose_valid"};
  vrs::DataPieceValue<uint8_t> confidence{"confidence"};  // 0 low, 1 medium, 2 high
  vrs::DataPieceValue<int64_t> poseTimestampNs{"pose_timestamp_ns"};
  vrs::DataPieceValue<vrs::Point3Df> originInHeadM{"origin_in_head_m"};
  vrs::DataPieceValue<vrs::Point3Df> directionInHead{"direction_in_head"};
  vrs::DataPieceValue<vrs::Point4Df> qxyzwInHead{"qxyzw_in_head"};
  vrs::DataPieceValue<vrs::Bool> geometricValid{"geometric_valid"};
  // Not the gaze's time: openness, eye-in-skull and pupil values are older than the gaze sample.
  vrs::DataPieceValue<int64_t> geometricTimestampNs{"geometric_timestamp_ns"};
  vrs::DataPieceValue<float> openness{"openness"};
  vrs::DataPieceValue<vrs::Point2Df> eyeInSkullXy{"eye_in_skull_xy"};
  vrs::DataPieceValue<vrs::Bool> pupilValid{"pupil_valid"};
  vrs::DataPieceValue<int64_t> pupilTimestampNs{"pupil_timestamp_ns"};
  vrs::DataPieceValue<float> pupilDiameter{"pupil_diameter"};  // unit not documented by the SDK
};

struct EyeGaze : public vrs::AutoDataLayout {
  static constexpr uint32_t kVersion = 1;
  // The tracker's sample time, which every gaze pose belongs to, and the time the poses were
  // queried for (the moment of the poll).
  vrs::DataPieceValue<int64_t> trackerTimestampNs{"tracker_timestamp_ns"};
  vrs::DataPieceValue<int64_t> trackerXrTimeNs{"tracker_xr_time_ns"};
  vrs::DataPieceValue<int64_t> queryTimestampNs{"query_timestamp_ns"};
  vrs::DataPieceValue<int64_t> queryXrTimeNs{"query_xr_time_ns"};
  vrs::DataPieceValue<int64_t> writeTimestampNs{"write_timestamp_ns"};
  // The combined gaze.
  vrs::DataPieceValue<vrs::Bool> gazeValid{"gaze_valid"};
  vrs::DataPieceValue<uint8_t> gazeConfidence{"gaze_confidence"};
  vrs::DataPieceValue<vrs::Point3Df> gazeOriginInHeadM{"gaze_origin_in_head_m"};
  vrs::DataPieceValue<vrs::Point3Df> gazeDirectionInHead{"gaze_direction_in_head"};
  vrs::DataPieceValue<vrs::Point4Df> gazeQxyzwInHead{"gaze_qxyzw_in_head"};
  EyeSide left{"left"};
  EyeSide right{"right"};
  vrs::DataPieceValue<vrs::Bool> fixationValid{"fixation_valid"};
  vrs::DataPieceValue<uint8_t> fixationConfidence{"fixation_confidence"};
  vrs::DataPieceValue<vrs::Point3Df> fixationPointInHeadM{"fixation_point_in_head_m"};
  // The combined gaze in `world`, placed by the runtime with the head pose at the tracker's sample
  // time (measured).
  vrs::DataPieceValue<vrs::Bool> gazeInWorldValid{"gaze_in_world_valid"};
  vrs::DataPieceValue<vrs::Point3Df> gazeOriginInWorldM{"gaze_origin_in_world_m"};
  vrs::DataPieceValue<vrs::Point3Df> gazeDirectionInWorld{"gaze_direction_in_world"};
  vrs::DataPieceValue<int32_t> posesXrResult{"poses_xr_result"};
  vrs::DataPieceValue<int32_t> geometricXrResult{"geometric_xr_result"};
  vrs::DataPieceValue<int32_t> pupilXrResult{"pupil_xr_result"};
  vrs::AutoDataLayoutEnd end;
};

struct GazeBehavior : public vrs::AutoDataLayout {
  static constexpr uint32_t kVersion = 1;
  vrs::DataPieceValue<int64_t> captureTimestampNs{"capture_timestamp_ns"};
  vrs::DataPieceValue<int64_t> xrTimeNs{"xr_time_ns"};
  vrs::DataPieceValue<vrs::Bool> valid{"valid"};
  vrs::DataPieceValue<uint8_t> behaviorType{"behavior_type"};  // ML GazeBehaviorType
  vrs::DataPieceValue<int64_t> onsetTimestampNs{"onset_timestamp_ns"};
  vrs::DataPieceValue<double> durationS{"duration_s"};
  vrs::DataPieceValue<vrs::Bool> metaValid{"meta_valid"};
  // Units are not documented by the SDK; the stream tag says so until they are measured on the device.
  vrs::DataPieceValue<float> amplitude{"amplitude"};
  vrs::DataPieceValue<float> direction{"direction"};
  vrs::DataPieceValue<float> velocity{"velocity"};
  vrs::DataPieceValue<int32_t> xrResult{"xr_result"};
  vrs::AutoDataLayoutEnd end;
};

struct HeadPoseConfig : public vrs::AutoDataLayout {
  static constexpr uint32_t kVersion = 1;
  vrs::DataPieceValue<double> nominalRateHz{"nominal_rate_hz"};
  vrs::DataPieceValue<double> queryDelayS{"query_delay_s"};
  vrs::AutoDataLayoutEnd end;
};

// T_world_head: the OpenXR VIEW space located in `world`. Velocities are in `world`.
struct HeadPose : public vrs::AutoDataLayout {
  static constexpr uint32_t kVersion = 2;
  vrs::DataPieceValue<int64_t> captureTimestampNs{"capture_timestamp_ns"};
  vrs::DataPieceValue<int64_t> xrTimeNs{"xr_time_ns"};
  vrs::DataPieceValue<int64_t> queryTimestampNs{"query_timestamp_ns"};
  vrs::DataPieceValue<uint64_t> locationFlags{"xr_location_flags"};
  vrs::DataPieceValue<uint64_t> velocityFlags{"xr_velocity_flags"};
  vrs::DataPieceValue<vrs::Point3Df> tWorldHeadTxyz{"T_world_head_txyz_m"};
  vrs::DataPieceValue<vrs::Point4Df> tWorldHeadQxyzw{"T_world_head_qxyzw"};
  vrs::DataPieceValue<vrs::Point3Df> linearVelocityInWorld{"linear_velocity_in_world_m_per_s"};
  vrs::DataPieceValue<vrs::Point3Df> angularVelocityInWorld{"angular_velocity_in_world_rad_per_s"};
  vrs::DataPieceValue<int32_t> xrResult{"xr_result"};
  vrs::AutoDataLayoutEnd end;
};

// The poses and fields of view the app rendered with. `T_world_*` only if in_world is true;
// otherwise they are in the space the app rendered in.
struct RenderedPose : public vrs::AutoDataLayout {
  static constexpr uint32_t kVersion = 2;
  vrs::DataPieceValue<int64_t> captureTimestampNs{"capture_timestamp_ns"};
  vrs::DataPieceValue<int64_t> xrTimeNs{"xr_time_ns"};
  vrs::DataPieceValue<int64_t> submitTimestampNs{"submit_timestamp_ns"};
  vrs::DataPieceValue<vrs::Bool> inWorld{"in_world"};
  vrs::DataPieceValue<uint32_t> viewCount{"view_count"};
  vrs::DataPieceValue<vrs::Point3Df> tWorldLeftTxyz{"T_world_leftview_txyz_m"};
  vrs::DataPieceValue<vrs::Point4Df> tWorldLeftQxyzw{"T_world_leftview_qxyzw"};
  vrs::DataPieceArray<float> leftFovRad{"leftview_fov_left_right_up_down_rad", 4};
  vrs::DataPieceValue<vrs::Point3Df> tWorldRightTxyz{"T_world_rightview_txyz_m"};
  vrs::DataPieceValue<vrs::Point4Df> tWorldRightQxyzw{"T_world_rightview_qxyzw"};
  vrs::DataPieceArray<float> rightFovRad{"rightview_fov_left_right_up_down_rad", 4};
  vrs::AutoDataLayoutEnd end;
};

// One accelerometer or gyroscope of the headset.
struct ImuConfig : public vrs::AutoDataLayout {
  static constexpr uint32_t kVersion = 1;
  vrs::DataPieceString sensorName{"sensor_name"};
  vrs::DataPieceString sensorVendor{"sensor_vendor"};
  vrs::DataPieceValue<int32_t> sensorType{"android_sensor_type"};  // 1 accelerometer, 4 gyroscope
  vrs::DataPieceValue<double> nominalRateHz{"nominal_rate_hz"};
  // What Android says of the sensor: the shortest time between samples, and the smallest step.
  vrs::DataPieceValue<int32_t> minDelayUs{"min_delay_us"};
  vrs::DataPieceValue<float> resolution{"resolution"};
  vrs::AutoDataLayoutEnd end;
};

// The samples of one sensor that arrived together.
struct ImuBatch : public vrs::AutoDataLayout {
  static constexpr uint32_t kVersion = 1;
  explicit ImuBatch(const std::string& valuesLabel) : values{valuesLabel} {}
  vrs::DataPieceValue<int64_t> arrivalTimestampNs{"arrival_timestamp_ns"};
  // One element per sample.
  vrs::DataPieceVector<int64_t> captureTimestampNs{"capture_timestamp_ns"};
  vrs::DataPieceVector<int64_t> captureMlTimeNs{"capture_mltime_ns"};  // what it was converted from
  vrs::DataPieceVector<vrs::Point3Df> values;
  vrs::AutoDataLayoutEnd end;
};

// One stream per clock domain: the same instant on CLOCK_MONOTONIC and in the domain.
struct TimeSyncConfig : public vrs::AutoDataLayout {
  static constexpr uint32_t kVersion = 1;
  vrs::DataPieceString domain{"domain"};
  vrs::DataPieceValue<double> sampleRateHz{"sample_rate_hz"};
  vrs::AutoDataLayoutEnd end;
};

struct TimeSyncData : public vrs::AutoDataLayout {
  static constexpr uint32_t kVersion = 1;
  vrs::DataPieceValue<int64_t> monotonicTimestampNs{"monotonic_timestamp_ns"};
  vrs::DataPieceValue<int64_t> domainTimestampNs{"domain_timestamp_ns"};
  vrs::AutoDataLayoutEnd end;
};

struct UnityFrame : public vrs::AutoDataLayout {
  static constexpr uint32_t kVersion = 2;
  vrs::DataPieceValue<int64_t> captureTimestampNs{"capture_timestamp_ns"};
  vrs::DataPieceValue<int64_t> frameCount{"unity_frame_count"};
  vrs::DataPieceValue<double> unityRealtimeS{"unity_realtime_s"};
  vrs::DataPieceValue<float> deltaTimeS{"delta_time_s"};
  vrs::DataPieceValue<int64_t> predictedDisplayTimestampNs{"predicted_display_timestamp_ns"};
  vrs::DataPieceValue<int64_t> predictedDisplayXrTimeNs{"predicted_display_xr_time_ns"};
  vrs::DataPieceValue<float> cpuMainThreadMs{"cpu_main_thread_ms"};
  vrs::DataPieceValue<float> cpuRenderThreadMs{"cpu_render_thread_ms"};
  vrs::DataPieceValue<float> gpuFrameMs{"gpu_frame_ms"};
  vrs::DataPieceValue<float> mainThreadCaptureMs{"main_thread_capture_ms"};
  vrs::DataPieceValue<float> lastWriteFrameMs{"last_native_write_frame_ms"};
  vrs::DataPieceValue<int64_t> gcAllocatedBytes{"gc_allocated_bytes"};
  vrs::AutoDataLayoutEnd end;
};

// Once a second: counters for every stream, indexed like stream_labels in the config record.
struct StatsConfig : public vrs::AutoDataLayout {
  static constexpr uint32_t kVersion = 1;
  vrs::DataPieceVector<std::string> streamLabels{"stream_labels"};
  vrs::AutoDataLayoutEnd end;
};

// Why a recording ended, in its last stats record.
enum class EndReason : uint8_t { kNone = 0, kStopped = 1, kSleep = 2, kStorageLow = 3 };

struct Stats : public vrs::AutoDataLayout {
  static constexpr uint32_t kVersion = 4;
  vrs::DataPieceValue<int64_t> captureTimestampNs{"capture_timestamp_ns"};
  vrs::DataPieceVector<uint64_t> framesIn{"frames_in"};
  vrs::DataPieceVector<uint64_t> framesWritten{"frames_written"};
  vrs::DataPieceVector<uint64_t> framesDropped{"frames_dropped"};
  vrs::DataPieceVector<uint64_t> bytesWritten{"bytes_written"};
  vrs::DataPieceVector<uint64_t> framesWithoutPoses{"frames_without_poses"};
  vrs::DataPieceVector<uint64_t> framesInputBusy{"frames_input_busy"};
  // Bytes handed to the writer thread and not yet written; records younger than 2 s are not counted.
  vrs::DataPieceValue<uint64_t> writerQueueBytes{"writer_queue_bytes"};
  vrs::DataPieceValue<double> processUserCpuS{"process_user_cpu_s"};
  vrs::DataPieceValue<double> processSystemCpuS{"process_system_cpu_s"};
  vrs::DataPieceValue<int64_t> processMaxRssKb{"process_max_rss_kb"};
  // True only in the record that Session::stop writes. A file without it was cut off.
  vrs::DataPieceValue<vrs::Bool> cleanStop{"clean_stop"};
  vrs::DataPieceValue<uint8_t> endReason{"end_reason"};  // EndReason
  vrs::AutoDataLayoutEnd end;
};

enum class WorldRecordKind : uint8_t { kWorld = 0, kChange = 1, kAppSpace = 2 };

// What `world` is, its changes and the app space's link to it.
struct WorldSpace : public vrs::AutoDataLayout {
  static constexpr uint32_t kVersion = 1;
  vrs::DataPieceValue<int64_t> captureTimestampNs{"capture_timestamp_ns"};
  vrs::DataPieceValue<uint8_t> kind{"kind"};  // WorldRecordKind
  vrs::DataPieceString worldSpaceType{"world_space_type"};
  vrs::DataPieceValue<int64_t> changeTimestampNs{"change_timestamp_ns"};
  vrs::DataPieceValue<int64_t> changeXrTimeNs{"change_xr_time_ns"};
  vrs::DataPieceValue<vrs::Point3Df> tNewOldTxyz{"T_newworld_oldworld_txyz_m"};
  vrs::DataPieceValue<vrs::Point4Df> tNewOldQxyzw{"T_newworld_oldworld_qxyzw"};
  vrs::DataPieceValue<vrs::Point3Df> tWorldAppTxyz{"T_world_app_txyz_m"};
  vrs::DataPieceValue<vrs::Point4Df> tWorldAppQxyzw{"T_world_app_qxyzw"};
  vrs::AutoDataLayoutEnd end;
};

// kRecorder: what the recorder itself did, such as not waiting for a camera to close.
enum class EventKind : uint8_t {
  kMark = 0,
  kSpanBegin = 1,
  kSpanEnd = 2,
  kState = 3,
  kRecorder = 4
};

struct Event : public vrs::AutoDataLayout {
  static constexpr uint32_t kVersion = 1;
  vrs::DataPieceValue<int64_t> captureTimestampNs{"capture_timestamp_ns"};
  vrs::DataPieceValue<int64_t> writeTimestampNs{"write_timestamp_ns"};
  vrs::DataPieceValue<uint8_t> kind{"kind"};
  vrs::DataPieceValue<int64_t> spanId{"span_id"};
  vrs::DataPieceString name{"name"};
  vrs::DataPieceString payloadJson{"payload_json"};
  vrs::AutoDataLayoutEnd end;
};

struct Calibration : public vrs::AutoDataLayout {
  static constexpr uint32_t kVersion = 1;
  vrs::DataPieceValue<int64_t> captureTimestampNs{"capture_timestamp_ns"};
  vrs::DataPieceValue<uint8_t> headsetFit{"headset_fit"};
  vrs::DataPieceValue<uint8_t> eyeCalibration{"eye_calibration"};
  vrs::AutoDataLayoutEnd end;
};

struct DeviceStatus : public vrs::AutoDataLayout {
  static constexpr uint32_t kVersion = 1;
  vrs::DataPieceValue<int64_t> captureTimestampNs{"capture_timestamp_ns"};
  vrs::DataPieceValue<float> batteryPercent{"battery_percent"};
  vrs::DataPieceValue<float> batteryTemperatureDegC{"battery_temperature_deg_c"};
  vrs::DataPieceValue<float> batteryVoltageV{"battery_voltage_v"};
  vrs::DataPieceValue<float> batteryCurrentA{"battery_current_a"};
  vrs::DataPieceValue<int32_t> plugged{"plugged"};
  vrs::DataPieceValue<int32_t> thermalStatus{"thermal_status"};
  vrs::DataPieceValue<int32_t> dimmerLevel{"dimmer_level"};
  vrs::DataPieceValue<int64_t> freeStorageBytes{"free_storage_bytes"};
  vrs::AutoDataLayoutEnd end;
};

}  // namespace ml2rec::layout
