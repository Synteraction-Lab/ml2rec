// VRS DataLayouts for every ml2rec stream.
#pragma once

#include <limits>

#include <vrs/DataLayout.h>
#include <vrs/DataPieces.h>

namespace ml2rec::layout {

constexpr float kNaNf = std::numeric_limits<float>::quiet_NaN();
constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

// ml2rec format v1. Field names say their units.
// Never change an existing field; add new ones and bump the layout's version. docs/format.md is
// the specification.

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
  // Bytes handed to the writer thread and not yet written; records younger than 2 s are not counted.
  vrs::DataPieceValue<uint64_t> writerQueueBytes{"writer_queue_bytes"};
  vrs::DataPieceValue<double> processUserCpuS{"process_user_cpu_s"};
  vrs::DataPieceValue<double> processSystemCpuS{"process_system_cpu_s"};
  vrs::DataPieceValue<int64_t> processMaxRssKb{"process_max_rss_kb"};
  // True only in the record that Session::stop writes. A file without it was cut off.
  vrs::DataPieceValue<vrs::Bool> cleanStop{"clean_stop"};
  vrs::AutoDataLayoutEnd end;
};

}  // namespace ml2rec::layout
