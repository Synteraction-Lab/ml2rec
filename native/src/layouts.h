// VRS DataLayouts. Where Aria has a layout, ours is a superset of it: the same labels and types,
// plus ML2 fields after them. VRS matches fields by type and label, so Aria's readers still read
// the shared fields. Never change an existing field; add new ones and bump the version.
#pragma once

#include <limits>

#include <vrs/DataLayout.h>
#include <vrs/DataLayoutConventions.h>
#include <vrs/DataPieces.h>

namespace ml2rec::layout {

namespace conv = vrs::datalayout_conventions;
constexpr float kNaNf = std::numeric_limits<float>::quiet_NaN();
constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

// projectaria_tools ImageSensorConfigRecordMetadata (v2), with the video fields always present.
struct ImageConfig : public vrs::AutoDataLayout {
  static constexpr uint32_t kVersion = 2;
  vrs::DataPieceString deviceType{"device_type"};
  vrs::DataPieceString deviceVersion{"device_version"};
  vrs::DataPieceString deviceSerial{"device_serial"};
  vrs::DataPieceValue<uint32_t> cameraId{"camera_id"};
  vrs::DataPieceValue<uint32_t> streamType{"stream_type"};
  vrs::DataPieceValue<uint32_t> streamIndex{"stream_index"};
  vrs::DataPieceString sensorModel{"sensor_model"};
  vrs::DataPieceString sensorSerial{"sensor_serial"};
  vrs::DataPieceValue<double> nominalRateHz{"nominal_rate"};
  vrs::DataPieceValue<conv::ImageSpecType> imageWidth{conv::kImageWidth};
  vrs::DataPieceValue<conv::ImageSpecType> imageHeight{conv::kImageHeight};
  vrs::DataPieceValue<conv::ImageSpecType> imageStride{conv::kImageStride};
  vrs::DataPieceValue<conv::ImageSpecType> imageStride2{conv::kImageStride2};
  vrs::DataPieceValue<conv::ImageSpecType> pixelFormat{conv::kImagePixelFormat};
  vrs::DataPieceValue<uint32_t> imagePlane2OffsetRows{"image_plane_2_offset_rows"};
  vrs::DataPieceValue<uint32_t> imagePlane3OffsetRows{"image_plane_3_offset_rows"};
  vrs::DataPieceValue<uint32_t> imageOrientation{"image_orientation"};
  vrs::DataPieceValue<uint32_t> shutterDirection{"shutter_direction"};
  vrs::DataPieceValue<double> exposureDurationMin{"exposure_duration.min"};
  vrs::DataPieceValue<double> exposureDurationMax{"exposure_duration.max"};
  vrs::DataPieceValue<double> gainMin{"gain.min"};
  vrs::DataPieceValue<double> gainMax{"gain.max"};
  vrs::DataPieceValue<double> gammaFactor{"gamma_factor"};
  vrs::DataPieceString factoryCalibration{"factory_calibration"};
  vrs::DataPieceString onlineCalibration{"online_calibration"};
  vrs::DataPieceString description{"description"};
  vrs::DataPieceString cameraMuxModeName{"camera_mux_mode_name"};
  vrs::DataPieceString videoCodecName{conv::kImageCodecName};
  // ML2 fields.
  vrs::DataPieceString encoderName{"encoder_name"};
  vrs::DataPieceString captureSource{"capture_source"};
  vrs::DataPieceValue<uint32_t> bitrateBps{"bitrate_bps"};
  vrs::AutoDataLayoutEnd end;
};

// projectaria_tools ImageSensorDataRecordMetadata (v2) with the video fields, plus ML2 fields.
struct ImageData : public vrs::AutoDataLayout {
  static constexpr uint32_t kVersion = 2;
  vrs::DataPieceValue<uint64_t> groupId{"group_id"};
  vrs::DataPieceValue<uint64_t> groupMask{"group_mask"};
  vrs::DataPieceValue<uint64_t> streamIndexMask{"stream_index_mask"};
  vrs::DataPieceValue<uint64_t> frameNumber{"frame_number"};
  vrs::DataPieceValue<uint32_t> frameTag{"frame_tag"};
  vrs::DataPieceValue<double> exposureDuration{"exposure_duration_s"};
  vrs::DataPieceValue<double> gain{"gain"};
  vrs::DataPieceValue<double> readoutDuration{"readout_duration_s"};
  vrs::DataPieceValue<int64_t> captureTimestampNs{"capture_timestamp_ns"};
  vrs::DataPieceValue<int64_t> captureTimestampInProcessingClockDomainNs{
      "capture_timestamp_in_processing_clock_domain_ns"};
  vrs::DataPieceValue<int64_t> arrivalTimestampNs{"arrival_timestamp_ns"};
  vrs::DataPieceValue<int64_t> processingStartTimestampNs{"processing_start_timestamp_ns"};
  vrs::DataPieceValue<double> temperature{"temperature_deg_c"};
  vrs::DataPieceVector<uint8_t> imageMetadata{"image_metadata"};
  vrs::DataPieceValue<double> keyFrameTimestamp{conv::kImageKeyFrameTimeStamp};
  vrs::DataPieceValue<conv::ImageSpecType> keyFrameIndex{conv::kImageKeyFrameIndex};
  vrs::DataPieceValue<double> focusDistanceMm{"focus_distance_mm", -1.0};
  // ML2 fields. raw_capture_timestamp_ns is in the clock named by the stream tag raw_time_clock.
  vrs::DataPieceValue<int64_t> rawCaptureTimestampNs{"raw_capture_timestamp_ns"};
  vrs::DataPieceValue<int64_t> encoderPtsUs{"encoder_pts_us"};
  vrs::DataPieceValue<vrs::Bool> intrinsicsValid{"intrinsics_valid"};
  vrs::DataPieceValue<vrs::Point2Df> intrinsicsImageSizePx{"intrinsics_image_size_px"};
  vrs::DataPieceValue<vrs::Point2Df> focalLengthPx{"focal_length_px"};
  vrs::DataPieceValue<vrs::Point2Df> principalPointPx{"principal_point_px"};
  vrs::DataPieceValue<float> fieldOfViewDeg{"field_of_view_deg"};
  vrs::DataPieceArray<float> distortionK1K2P1P2K3{"distortion_k1_k2_p1_p2_k3", 5};
  vrs::DataPieceValue<vrs::Bool> poseValid{"pose_valid"};
  vrs::DataPieceValue<vrs::Point3Df> tWorldCameraTxyz{"T_world_camera_txyz"};
  vrs::DataPieceValue<vrs::Point4Df> tWorldCameraQxyzw{"T_world_camera_qxyzw"};
  vrs::AutoDataLayoutEnd end;
};

// projectaria_tools EyeGazeConfigurationLayout (v2), plus ML2 fields.
struct EyeGazeConfig : public vrs::AutoDataLayout {
  static constexpr uint32_t kVersion = 2;
  vrs::DataPieceValue<uint32_t> streamId{"stream_id"};
  vrs::DataPieceString algorithmVersion{"algorithm_version"};
  vrs::DataPieceString algorithmName{"algorithm_name"};
  vrs::DataPieceValue<double> nominalRateHz{"nominal_rate_hz"};
  vrs::DataPieceValue<vrs::Bool> userCalibrated{"user_calibrated"};
  vrs::DataPieceValue<float> userCalibrationError{"user_calibration_error"};
  vrs::DataPieceString userCalibrationParamsJson{"user_calibration_params_json"};
  vrs::DataPieceValue<uint32_t> fieldProvenanceSingle{"field_provenance_single"};
  vrs::DataPieceValue<uint32_t> fieldProvenanceCombined{"field_provenance_combined"};
  // ML2 fields.
  vrs::DataPieceValue<float> eyeWidthMax{"eye_width_max"};
  vrs::DataPieceValue<float> eyeHeightMax{"eye_height_max"};
  vrs::AutoDataLayoutEnd end;
};

struct SingleEyeGaze : public vrs::DataLayoutStruct {
  DATA_LAYOUT_STRUCT(SingleEyeGaze)
  vrs::DataPieceValue<vrs::Bool> gazeOriginValid{"gaze_origin_valid"};
  vrs::DataPieceValue<vrs::Point3Df> gazeOriginInDeviceMeterXyz{"gaze_origin_in_device_meter_xyz"};
  vrs::DataPieceValue<vrs::Bool> gazeDirectionValid{"gaze_direction_valid"};
  vrs::DataPieceValue<vrs::Point3Df> gazeDirectionInDeviceNormalizedXyz{
      "gaze_direction_in_device_normalized_xyz"};
  vrs::DataPieceValue<vrs::Bool> entrancePupilPositionValid{"entrance_pupil_position_valid"};
  vrs::DataPieceValue<vrs::Point3Df> entrancePupilPositionInDeviceMeterXyz{
      "entrance_pupil_position_in_device_meter_xyz"};
  vrs::DataPieceValue<vrs::Bool> pupilDiameterValid{"pupil_diameter_valid"};
  vrs::DataPieceValue<float> pupilDiameterMeter{"pupil_diameter_meter"};
  vrs::DataPieceValue<vrs::Bool> blinkValid{"blink_valid"};
  vrs::DataPieceValue<vrs::Bool> blink{"blink"};
  vrs::DataPieceValue<float> validScore{"valid_score", kNaNf};
};

// ML2 per-eye fields that Aria has no place for.
struct SingleEyeMl2 : public vrs::DataLayoutStruct {
  DATA_LAYOUT_STRUCT(SingleEyeMl2)
  vrs::DataPieceValue<uint8_t> confidence{"confidence"};  // 0 low, 1 medium, 2 high
  vrs::DataPieceValue<int64_t> poseTimestampNs{"pose_timestamp_ns"};
  vrs::DataPieceValue<vrs::Point4Df> poseInDeviceQxyzw{"pose_in_device_qxyzw"};
  vrs::DataPieceValue<vrs::Bool> geometricValid{"geometric_valid"};
  vrs::DataPieceValue<int64_t> geometricTimestampNs{"geometric_timestamp_ns"};
  vrs::DataPieceValue<float> openness{"openness"};
  vrs::DataPieceValue<vrs::Point2Df> eyeInSkullPosition{"eye_in_skull_position"};
  vrs::DataPieceValue<int64_t> pupilTimestampNs{"pupil_timestamp_ns"};
};

// projectaria_tools EyeGazeLayout (v2), plus ML2 fields. "device" is the OpenXR VIEW space.
struct EyeGaze : public vrs::AutoDataLayout {
  static constexpr uint32_t kVersion = 2;
  vrs::DataPieceValue<int64_t> trackerTimestampNs{"tracker_timestamp_ns"};
  vrs::DataPieceValue<int64_t> systemTimestampNs{"system_timestamp_ns"};
  SingleEyeGaze leftEye{"left_eye"};
  SingleEyeGaze rightEye{"right_eye"};
  vrs::DataPieceValue<vrs::Bool> gazeOriginCombinedInDeviceValid{
      "gaze_origin_combined_in_device_valid"};
  vrs::DataPieceValue<vrs::Point3Df> gazeOriginCombinedInDeviceMeterXyz{
      "gaze_origin_combined_in_device_meter_xyz"};
  vrs::DataPieceValue<vrs::Bool> gazeDirectionCombinedInDeviceValid{
      "gaze_direction_combined_in_device_valid"};
  vrs::DataPieceValue<vrs::Point3Df> gazeDirectionCombinedInDeviceNormalizedXyz{
      "gaze_direction_combined_in_device_normalized_xyz"};
  vrs::DataPieceValue<vrs::Bool> convergenceDistanceValid{"convergence_distance_valid"};
  vrs::DataPieceValue<float> convergenceDistanceMeter{"convergence_distance_meter"};
  vrs::DataPieceValue<vrs::Bool> interocularDistanceValid{"interocular_distance_valid"};
  vrs::DataPieceValue<float> interocularDistanceMeter{"interocular_distance_meter"};
  vrs::DataPieceValue<vrs::Bool> foveatedGazeEnabled{"foveated_gaze_enabled"};
  vrs::DataPieceValue<uint8_t> foveatedGazeTrackingStateType{"foveated_gaze_tracking_state_type"};
  vrs::DataPieceValue<vrs::Point3Df> foveatedGazeDirectionCombinedInDeviceNormalizedXyz{
      "foveated_gaze_direction_combined_in_device_normalized_xyz"};
  vrs::DataPieceValue<vrs::Bool> spatialGazePointValid{"spatial_gaze_point_valid"};
  vrs::DataPieceValue<vrs::Point3Df> spatialGazePointInDeviceMeterXyz{
      "spatial_gaze_point_in_device_meter_xyz"};
  // ML2 fields.
  SingleEyeMl2 leftEyeMl2{"left_eye_ml2"};
  SingleEyeMl2 rightEyeMl2{"right_eye_ml2"};
  vrs::DataPieceValue<uint8_t> gazeConfidence{"gaze_confidence"};
  vrs::DataPieceValue<vrs::Point4Df> gazePoseInDeviceQxyzw{"gaze_pose_in_device_qxyzw"};
  vrs::DataPieceValue<uint8_t> fixationConfidence{"fixation_confidence"};
  vrs::DataPieceValue<int64_t> posesQueryTimestampNs{"poses_query_timestamp_ns"};
  vrs::DataPieceValue<int64_t> posesQueryXrTimeNs{"poses_query_xr_time_ns"};
  vrs::DataPieceValue<int64_t> trackerXrTimeNs{"tracker_xr_time_ns"};
  // The combined gaze located again at the tracker's own sample time (pose-timing check).
  vrs::DataPieceValue<vrs::Bool> gazeAtSampleTimeValid{"gaze_at_sample_time_valid"};
  vrs::DataPieceValue<vrs::Point3Df> gazeOriginAtSampleTimeInDeviceMeterXyz{
      "gaze_origin_at_sample_time_in_device_meter_xyz"};
  vrs::DataPieceValue<vrs::Point3Df> gazeDirectionAtSampleTimeInDeviceNormalizedXyz{
      "gaze_direction_at_sample_time_in_device_normalized_xyz"};
  // The combined gaze in the app (world) space at the query time.
  vrs::DataPieceValue<vrs::Bool> gazeInWorldValid{"gaze_in_world_valid"};
  vrs::DataPieceValue<vrs::Point3Df> gazeOriginInWorldMeterXyz{"gaze_origin_in_world_meter_xyz"};
  vrs::DataPieceValue<vrs::Point3Df> gazeDirectionInWorldNormalizedXyz{
      "gaze_direction_in_world_normalized_xyz"};
  vrs::DataPieceValue<int32_t> posesResult{"poses_xr_result"};
  vrs::DataPieceValue<int32_t> geometricResult{"geometric_xr_result"};
  vrs::DataPieceValue<int32_t> pupilResult{"pupil_xr_result"};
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
  // Units are not documented by the SDK; the stream tag says so until M0 measures them.
  vrs::DataPieceValue<float> amplitude{"amplitude"};
  vrs::DataPieceValue<float> direction{"direction"};
  vrs::DataPieceValue<float> velocity{"velocity"};
  vrs::DataPieceValue<int32_t> xrResult{"xr_result"};
  vrs::AutoDataLayoutEnd end;
};

// Head pose: field names follow Aria's VIO layout; the flavor is our own (magicleap2/head).
struct HeadPose : public vrs::AutoDataLayout {
  static constexpr uint32_t kVersion = 1;
  vrs::DataPieceValue<int64_t> captureTimestampNs{"capture_timestamp_ns"};
  vrs::DataPieceValue<int64_t> xrTimeNs{"xr_time_ns"};
  vrs::DataPieceValue<uint64_t> locationFlags{"xr_location_flags"};
  vrs::DataPieceValue<uint64_t> velocityFlags{"xr_velocity_flags"};
  vrs::DataPieceValue<vrs::Point3Df> txyzOdometryDevice{"txyz_odometry_device"};
  vrs::DataPieceValue<vrs::Point4Df> qxyzwOdometryDevice{"qxyzw_odometry_device"};
  vrs::DataPieceValue<vrs::Point3Df> deviceLinearVelocityOdometry{"device_linear_velocity_odometry"};
  vrs::DataPieceValue<vrs::Point3Df> angularVelocityDevice{"angular_velocity_device"};
  vrs::DataPieceValue<int32_t> xrResult{"xr_result"};
  vrs::AutoDataLayoutEnd end;
};

// projectaria_tools TimeSyncConfigRecordMetadata / TimeSyncDataRecordMetadata (v1).
struct TimeSyncConfig : public vrs::AutoDataLayout {
  static constexpr uint32_t kVersion = 1;
  vrs::DataPieceValue<uint32_t> streamId{"stream_id"};
  vrs::DataPieceValue<double> sampleRateHz{"sample_rate_hz"};
  vrs::DataPieceString mode{"mode"};
  vrs::AutoDataLayoutEnd end;
};

struct TimeSyncData : public vrs::AutoDataLayout {
  static constexpr uint32_t kVersion = 1;
  vrs::DataPieceValue<int64_t> monotonicTimestampNs{"monotonic_timestamp_ns"};
  vrs::DataPieceValue<int64_t> realTimestampNs{"real_timestamp_ns"};
  vrs::DataPieceValue<uint32_t> broadcasterId{"broadcaster_id"};
  vrs::AutoDataLayoutEnd end;
};

struct UnityFrame : public vrs::AutoDataLayout {
  static constexpr uint32_t kVersion = 1;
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
  vrs::DataPieceValue<float> nativeWriteFrameMs{"native_write_frame_ms"};
  vrs::DataPieceValue<int64_t> gcAllocatedBytes{"gc_allocated_bytes"};
  vrs::AutoDataLayoutEnd end;
};

// Once a second: counters for every stream, indexed like stream_labels in the config record.
struct StatsConfig : public vrs::AutoDataLayout {
  static constexpr uint32_t kVersion = 1;
  vrs::DataPieceVector<std::string> streamLabels{"stream_labels"};
  vrs::AutoDataLayoutEnd end;
};

struct Stats : public vrs::AutoDataLayout {
  static constexpr uint32_t kVersion = 1;
  vrs::DataPieceValue<int64_t> captureTimestampNs{"capture_timestamp_ns"};
  vrs::DataPieceVector<uint64_t> framesIn{"frames_in"};
  vrs::DataPieceVector<uint64_t> framesWritten{"frames_written"};
  vrs::DataPieceVector<uint64_t> framesDropped{"frames_dropped"};
  vrs::DataPieceVector<uint64_t> bytesWritten{"bytes_written"};
  vrs::DataPieceValue<uint64_t> writerQueueBytes{"writer_queue_bytes"};
  vrs::DataPieceValue<double> processUserCpuS{"process_user_cpu_s"};
  vrs::DataPieceValue<double> processSystemCpuS{"process_system_cpu_s"};
  vrs::DataPieceValue<int64_t> processMaxRssKb{"process_max_rss_kb"};
  vrs::AutoDataLayoutEnd end;
};

struct DummyData : public vrs::AutoDataLayout {
  static constexpr uint32_t kVersion = 1;
  vrs::DataPieceValue<int64_t> captureTimestampNs{"capture_timestamp_ns"};
  vrs::DataPieceValue<uint64_t> sequence{"sequence"};
  vrs::AutoDataLayoutEnd end;
};

}  // namespace ml2rec::layout
