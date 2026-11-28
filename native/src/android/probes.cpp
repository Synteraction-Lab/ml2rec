#include "android/probes.h"

#include <android/log.h>
#include <camera/NdkCameraManager.h>
#include <camera/NdkCameraMetadataTags.h>
#include <media/NdkMediaCodec.h>
#include <media/NdkMediaFormat.h>
#include <sys/resource.h>
#include <sys/stat.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <sstream>
#include <thread>
#include <vector>

#include "android/ml_perception.h"
#include "clock.h"
#include "ml2rec/ml2rec.h"

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "ml2rec", __VA_ARGS__)

namespace ml2rec {
namespace {

constexpr int32_t kNv12 = 21;
constexpr uint32_t kKeyFrame = 1;

double cpuSeconds() {
  rusage u{};
  getrusage(RUSAGE_SELF, &u);
  return u.ru_utime.tv_sec + u.ru_utime.tv_usec * 1e-6 + u.ru_stime.tv_sec +
         u.ru_stime.tv_usec * 1e-6;
}

std::string quote(const std::string& s) {
  std::string out = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') out += '\\';
    if (c == '\n') {
      out += "\\n";
      continue;
    }
    out += c;
  }
  return out + "\"";
}

// A synthetic NV12 frame: a moving gradient, and the frame index as 16 black or white 32x32
// cells along the top, so a decoder can check which frame it got.
void drawFrame(uint8_t* buf, int width, int height, int stride, int slice, int index) {
  for (int y = 0; y < height; ++y) {
    uint8_t* row = buf + y * stride;
    for (int x = 0; x < width; ++x) {
      row[x] = static_cast<uint8_t>((x + y + index * 4) & 0xff) / 2 + 32;
    }
  }
  for (int bit = 0; bit < 16; ++bit) {
    const uint8_t v = ((index >> bit) & 1) ? 235 : 16;
    for (int y = 0; y < 32 && y < height; ++y) {
      std::memset(buf + y * stride + bit * 32, v, 32);
    }
  }
  std::memset(buf + stride * slice, 128, static_cast<size_t>(stride) * height / 2);
}

struct EncodeRun {
  bool created = false;
  bool configured = false;
  bool started = false;
  std::string name;
  std::string inputFormat;
  std::string outputFormat;
  int framesIn = 0;
  int framesOut = 0;
  int inputBusy = 0;
  bool ptsExact = true;
  bool ptsIncreasing = true;
  int firstOutputAfterInputs = -1;
  double firstOutputMs = -1;
  int keyframes = 0;
  bool keyframesHaveParameterSets = true;
  bool codecConfigSeen = false;
  int keyframeAfterSyncRequest = -1;
  bool eos = false;
  uint64_t bytes = 0;
  double wallS = 0;
  double cpuS = 0;
  std::vector<int> keyIndices;
};

int firstNal(const uint8_t* d, size_t n, bool hevc) {
  for (size_t i = 0; i + 4 < n; ++i) {
    if (d[i] == 0 && d[i + 1] == 0 && d[i + 2] == 1) {
      return hevc ? (d[i + 3] >> 1) & 0x3f : d[i + 3] & 0x1f;
    }
  }
  return -1;
}

// Encodes `frames` synthetic frames, paced at `fps` when `realtime`, and records the behaviour
// the design depends on. Writes the elementary stream to `esPath` when not empty.
EncodeRun runEncoder(const char* mime, int width, int height, float fps, int bitrate,
                     int bitrateMode, int frames, bool realtime, int syncAt,
                     const std::string& esPath) {
  EncodeRun r;
  const bool hevc = std::strcmp(mime, "video/hevc") == 0;
  AMediaCodec* codec = AMediaCodec_createEncoderByType(mime);
  if (codec == nullptr) return r;
  r.created = true;
  char* name = nullptr;
  if (AMediaCodec_getName(codec, &name) == AMEDIA_OK && name) {
    r.name = name;
    AMediaCodec_releaseName(codec, name);
  }
  AMediaFormat* f = AMediaFormat_new();
  AMediaFormat_setString(f, AMEDIAFORMAT_KEY_MIME, mime);
  AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_WIDTH, width);
  AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_HEIGHT, height);
  AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_COLOR_FORMAT, kNv12);
  AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_BIT_RATE, bitrate);
  AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_BITRATE_MODE, bitrateMode);
  if (bitrateMode == 0) AMediaFormat_setInt32(f, "quality", 80);
  AMediaFormat_setFloat(f, AMEDIAFORMAT_KEY_FRAME_RATE, fps);
  AMediaFormat_setFloat(f, AMEDIAFORMAT_KEY_I_FRAME_INTERVAL, 1.0f);
  AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_PRIORITY, 0);
  AMediaFormat_setInt32(f, "max-bframes", 0);
  AMediaFormat_setInt32(f, "prepend-sps-pps-to-idr-frames", 1);
  r.configured =
      AMediaCodec_configure(codec, f, nullptr, nullptr, AMEDIACODEC_CONFIGURE_FLAG_ENCODE) ==
      AMEDIA_OK;
  AMediaFormat_delete(f);
  if (!r.configured || AMediaCodec_start(codec) != AMEDIA_OK) {
    AMediaCodec_delete(codec);
    return r;
  }
  r.started = true;
  int32_t stride = width, slice = height;
  if (AMediaFormat* in = AMediaCodec_getInputFormat(codec)) {
    r.inputFormat = AMediaFormat_toString(in);
    AMediaFormat_getInt32(in, AMEDIAFORMAT_KEY_STRIDE, &stride);
    AMediaFormat_getInt32(in, AMEDIAFORMAT_KEY_SLICE_HEIGHT, &slice);
    AMediaFormat_delete(in);
    if (stride < width) stride = width;
    if (slice < height) slice = height;
  }
  FILE* es = esPath.empty() ? nullptr : std::fopen(esPath.c_str(), "wb");
  std::set<int64_t> inputs;
  int64_t lastOut = -1;
  const int64_t periodUs = static_cast<int64_t>(1e6 / fps);
  const double cpu0 = cpuSeconds();
  const int64_t t0 = monotonicNs();
  int next = 0;
  bool inputDone = false;
  int keyAfterSync = -1;
  auto drainOnce = [&](int64_t timeoutUs) {
    AMediaCodecBufferInfo info{};
    const ssize_t idx = AMediaCodec_dequeueOutputBuffer(codec, &info, timeoutUs);
    if (idx == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) {
      AMediaFormat* out = AMediaCodec_getOutputFormat(codec);
      r.outputFormat = AMediaFormat_toString(out);
      AMediaFormat_delete(out);
      return true;
    }
    if (idx < 0) return false;
    size_t cap = 0;
    uint8_t* buf = AMediaCodec_getOutputBuffer(codec, idx, &cap);
    const uint8_t* d = buf + info.offset;
    if (info.flags & AMEDIACODEC_BUFFER_FLAG_CODEC_CONFIG) {
      r.codecConfigSeen = true;
      if (es) std::fwrite(d, 1, info.size, es);
    } else if (info.size > 0) {
      if (r.framesOut == 0) {
        r.firstOutputAfterInputs = next;
        r.firstOutputMs = (monotonicNs() - t0) * 1e-6;
      }
      r.framesOut++;
      r.bytes += info.size;
      if (!inputs.count(info.presentationTimeUs)) r.ptsExact = false;
      if (info.presentationTimeUs <= lastOut) r.ptsIncreasing = false;
      lastOut = info.presentationTimeUs;
      const int frameIndex = static_cast<int>(info.presentationTimeUs / periodUs);
      if (info.flags & kKeyFrame) {
        r.keyframes++;
        r.keyIndices.push_back(frameIndex);
        const int nal = firstNal(d, info.size, hevc);
        if (nal != (hevc ? 32 : 7)) r.keyframesHaveParameterSets = false;
        if (syncAt >= 0 && frameIndex >= syncAt && keyAfterSync < 0) keyAfterSync = frameIndex;
      }
      if (es) std::fwrite(d, 1, info.size, es);
    }
    if (info.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) r.eos = true;
    AMediaCodec_releaseOutputBuffer(codec, idx, false);
    return true;
  };
  while (!r.eos) {
    if (!inputDone) {
      if (realtime) {
        const int64_t due = t0 + static_cast<int64_t>(next * 1e9 / fps);
        const int64_t wait = due - monotonicNs();
        if (wait > 0) std::this_thread::sleep_for(std::chrono::nanoseconds(wait));
      }
      if (next == syncAt) {
        AMediaFormat* p = AMediaFormat_new();
        AMediaFormat_setInt32(p, "request-sync", 0);
        AMediaCodec_setParameters(codec, p);
        AMediaFormat_delete(p);
      }
      const ssize_t idx = AMediaCodec_dequeueInputBuffer(codec, realtime ? 0 : 20000);
      if (idx >= 0) {
        size_t cap = 0;
        uint8_t* buf = AMediaCodec_getInputBuffer(codec, idx, &cap);
        const int64_t pts = next * periodUs;
        if (next < frames) {
          drawFrame(buf, width, height, stride, slice, next);
          inputs.insert(pts);
          AMediaCodec_queueInputBuffer(codec, idx, 0, static_cast<size_t>(stride) * slice * 3 / 2,
                                       pts, 0);
          r.framesIn++;
          next++;
        } else {
          AMediaCodec_queueInputBuffer(codec, idx, 0, 0, pts, AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM);
          inputDone = true;
        }
      } else if (realtime) {
        r.inputBusy++;
        next++;  // a real camera frame would be dropped here
      }
    }
    while (drainOnce(inputDone ? 20000 : 0)) {
    }
    if (inputDone && monotonicNs() - t0 > 60e9) break;
  }
  r.keyframeAfterSyncRequest = keyAfterSync;
  r.wallS = (monotonicNs() - t0) * 1e-9;
  r.cpuS = cpuSeconds() - cpu0;
  if (es) std::fclose(es);
  AMediaCodec_stop(codec);
  AMediaCodec_delete(codec);
  return r;
}

std::string runJson(const EncodeRun& r) {
  std::ostringstream o;
  o << "{\"created\":" << r.created << ",\"configured\":" << r.configured
    << ",\"started\":" << r.started << ",\"name\":" << quote(r.name)
    << ",\"frames_in\":" << r.framesIn << ",\"frames_out\":" << r.framesOut
    << ",\"input_busy_drops\":" << r.inputBusy << ",\"pts_exact\":" << r.ptsExact
    << ",\"pts_strictly_increasing\":" << r.ptsIncreasing
    << ",\"first_output_after_inputs\":" << r.firstOutputAfterInputs
    << ",\"first_output_ms\":" << r.firstOutputMs << ",\"keyframes\":" << r.keyframes
    << ",\"keyframes_start_with_parameter_sets\":" << r.keyframesHaveParameterSets
    << ",\"codec_config_buffer\":" << r.codecConfigSeen
    << ",\"keyframe_after_sync_request\":" << r.keyframeAfterSyncRequest
    << ",\"end_of_stream\":" << r.eos << ",\"bytes\":" << r.bytes
    << ",\"bytes_per_frame\":" << (r.framesOut ? r.bytes / r.framesOut : 0)
    << ",\"wall_s\":" << r.wallS << ",\"cpu_s\":" << r.cpuS
    << ",\"cpu_cores_used\":" << (r.wallS > 0 ? r.cpuS / r.wallS : 0) << ",\"key_indices\":[";
  for (size_t i = 0; i < r.keyIndices.size() && i < 64; ++i) o << (i ? "," : "") << r.keyIndices[i];
  o << "],\"input_format\":" << quote(r.inputFormat) << ",\"output_format\":"
    << quote(r.outputFormat) << "}";
  return o.str();
}

// How many encoders of one size can run at once: create, configure and start until one fails.
std::string sessionLimit(const char* mime, int width, int height, int maxCodecs) {
  std::vector<AMediaCodec*> codecs;
  std::string failure;
  for (int i = 0; i < maxCodecs; ++i) {
    AMediaCodec* c = AMediaCodec_createEncoderByType(mime);
    if (c == nullptr) {
      failure = "create";
      break;
    }
    AMediaFormat* f = AMediaFormat_new();
    AMediaFormat_setString(f, AMEDIAFORMAT_KEY_MIME, mime);
    AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_WIDTH, width);
    AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_HEIGHT, height);
    AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_COLOR_FORMAT, kNv12);
    AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_BIT_RATE, 4000000);
    AMediaFormat_setFloat(f, AMEDIAFORMAT_KEY_FRAME_RATE, 30.0f);
    AMediaFormat_setFloat(f, AMEDIAFORMAT_KEY_I_FRAME_INTERVAL, 1.0f);
    const bool ok =
        AMediaCodec_configure(c, f, nullptr, nullptr, AMEDIACODEC_CONFIGURE_FLAG_ENCODE) ==
            AMEDIA_OK &&
        AMediaCodec_start(c) == AMEDIA_OK;
    AMediaFormat_delete(f);
    if (!ok) {
      failure = "configure_or_start";
      AMediaCodec_delete(c);
      break;
    }
    codecs.push_back(c);
  }
  const size_t n = codecs.size();
  for (AMediaCodec* c : codecs) {
    AMediaCodec_stop(c);
    AMediaCodec_delete(c);
  }
  std::ostringstream o;
  o << "{\"mime\":" << quote(mime) << ",\"width\":" << width << ",\"height\":" << height
    << ",\"started\":" << n << ",\"tried_up_to\":" << maxCodecs
    << ",\"first_failure\":" << quote(failure) << "}";
  return o.str();
}

}  // namespace

int probeEncoders(const std::string& outDir) {
  mkdir(outDir.c_str(), 0775);
  std::ostringstream o;
  o << "{\"probe\":\"encoders\",\"t_ns\":" << monotonicNs() << ",\"perception\":"
    << MlPerception::get().status() << ",\"behaviour\":{";
  const char* mimes[2] = {"video/hevc", "video/avc"};
  for (int m = 0; m < 2; ++m) {
    LOGI("encoder probe: %s behaviour", mimes[m]);
    const std::string es = outDir + (m == 0 ? "/probe_1440x1080.h265" : "/probe_1440x1080.h264");
    // 10 s at 30 fps in real time: timing, order, keyframes, CPU.
    const EncodeRun r = runEncoder(mimes[m], 1440, 1080, 30, 4000000, 1, 300, true, 150, es);
    o << (m ? "," : "") << quote(mimes[m]) << ":" << runJson(r);
  }
  o << "},\"bitrate_modes\":{";
  const char* modeNames[3] = {"cq", "vbr", "cbr"};
  for (int mode = 0; mode < 3; ++mode) {
    LOGI("encoder probe: hevc bitrate mode %s", modeNames[mode]);
    const EncodeRun r = runEncoder("video/hevc", 1440, 1080, 30, 4000000, mode, 60, false, -1, "");
    o << (mode ? "," : "") << quote(modeNames[mode]) << ":" << runJson(r);
  }
  o << "},\"bitrates\":[";
  const int rates[4] = {2000000, 4000000, 8000000, 12000000};
  for (int i = 0; i < 4; ++i) {
    LOGI("encoder probe: hevc %d bps", rates[i]);
    const std::string es = outDir + "/probe_hevc_" + std::to_string(rates[i] / 1000000) + "mbps.h265";
    const EncodeRun r = runEncoder("video/hevc", 1440, 1080, 30, rates[i], 1, 90, true, -1, es);
    o << (i ? "," : "") << "{\"bitrate_bps\":" << rates[i] << ",\"run\":" << runJson(r) << "}";
  }
  o << "],\"session_limits\":[";
  LOGI("encoder probe: session limits");
  o << sessionLimit("video/hevc", 1920, 1080, 12) << ","
    << sessionLimit("video/hevc", 1440, 1080, 12) << ","
    << sessionLimit("video/hevc", 3840, 2160, 4) << ","
    << sessionLimit("video/avc", 1920, 1080, 12) << "]}";
  const std::string path = outDir + "/encoder_probe.json";
  FILE* f = std::fopen(path.c_str(), "w");
  if (f == nullptr) return ML2REC_ERR_IO;
  const std::string s = o.str();
  std::fwrite(s.data(), 1, s.size(), f);
  std::fclose(f);
  LOGI("encoder probe written to %s", path.c_str());
  return ML2REC_OK;
}

namespace {

const std::map<uint32_t, const char*>& tagNames() {
  static const std::map<uint32_t, const char*> names = {
      {ACAMERA_LENS_FACING, "lens.facing"},
      {ACAMERA_LENS_POSE_ROTATION, "lens.pose_rotation"},
      {ACAMERA_LENS_POSE_TRANSLATION, "lens.pose_translation"},
      {ACAMERA_LENS_POSE_REFERENCE, "lens.pose_reference"},
      {ACAMERA_LENS_INTRINSIC_CALIBRATION, "lens.intrinsic_calibration"},
      {ACAMERA_LENS_DISTORTION, "lens.distortion"},
      {ACAMERA_SENSOR_INFO_TIMESTAMP_SOURCE, "sensor.info.timestamp_source"},
      {ACAMERA_SENSOR_INFO_ACTIVE_ARRAY_SIZE, "sensor.info.active_array_size"},
      {ACAMERA_SENSOR_INFO_PIXEL_ARRAY_SIZE, "sensor.info.pixel_array_size"},
      {ACAMERA_SENSOR_INFO_EXPOSURE_TIME_RANGE, "sensor.info.exposure_time_range"},
      {ACAMERA_SENSOR_INFO_SENSITIVITY_RANGE, "sensor.info.sensitivity_range"},
      {ACAMERA_SENSOR_ORIENTATION, "sensor.orientation"},
      {ACAMERA_SCALER_AVAILABLE_STREAM_CONFIGURATIONS, "scaler.available_stream_configurations"},
      {ACAMERA_SCALER_AVAILABLE_MIN_FRAME_DURATIONS, "scaler.available_min_frame_durations"},
      {ACAMERA_CONTROL_AE_AVAILABLE_TARGET_FPS_RANGES, "control.ae_available_target_fps_ranges"},
      {ACAMERA_INFO_SUPPORTED_HARDWARE_LEVEL, "info.supported_hardware_level"},
      {ACAMERA_REQUEST_AVAILABLE_CAPABILITIES, "request.available_capabilities"},
      {ACAMERA_REQUEST_AVAILABLE_RESULT_KEYS, "request.available_result_keys"},
      {ACAMERA_REQUEST_AVAILABLE_REQUEST_KEYS, "request.available_request_keys"},
      {ACAMERA_REQUEST_MAX_NUM_OUTPUT_STREAMS, "request.max_num_output_streams"},
      {ACAMERA_SYNC_MAX_LATENCY, "sync.max_latency"},
  };
  return names;
}

void appendEntry(std::ostringstream& o, const ACameraMetadata_const_entry& e) {
  const auto& names = tagNames();
  auto it = names.find(e.tag);
  char hex[16];
  std::snprintf(hex, sizeof(hex), "0x%08X", e.tag);
  o << "{\"tag\":\"" << hex << "\",\"name\":" << quote(it != names.end() ? it->second : "")
    << ",\"type\":" << static_cast<int>(e.type) << ",\"count\":" << e.count << ",\"values\":[";
  const uint32_t n = e.count < 512 ? e.count : 512;
  for (uint32_t i = 0; i < n; ++i) {
    if (i) o << ",";
    switch (e.type) {
      case ACAMERA_TYPE_BYTE: o << static_cast<int>(e.data.u8[i]); break;
      case ACAMERA_TYPE_INT32: o << e.data.i32[i]; break;
      case ACAMERA_TYPE_FLOAT: o << e.data.f[i]; break;
      case ACAMERA_TYPE_INT64: o << e.data.i64[i]; break;
      case ACAMERA_TYPE_DOUBLE: o << e.data.d[i]; break;
      case ACAMERA_TYPE_RATIONAL:
        o << "[" << e.data.r[i].numerator << "," << e.data.r[i].denominator << "]";
        break;
      default: o << "null";
    }
  }
  o << "]}";
}

}  // namespace

int probeCamera2(const std::string& outJsonPath) {
  ACameraManager* manager = ACameraManager_create();
  ACameraIdList* ids = nullptr;
  std::ostringstream o;
  o << "{\"probe\":\"camera2\",\"cameras\":[";
  const camera_status_t st = ACameraManager_getCameraIdList(manager, &ids);
  if (st == ACAMERA_OK && ids != nullptr) {
    for (int i = 0; i < ids->numCameras; ++i) {
      o << (i ? "," : "") << "{\"id\":" << quote(ids->cameraIds[i]) << ",\"characteristics\":[";
      ACameraMetadata* chars = nullptr;
      if (ACameraManager_getCameraCharacteristics(manager, ids->cameraIds[i], &chars) ==
          ACAMERA_OK) {
        int32_t count = 0;
        const uint32_t* tags = nullptr;
        ACameraMetadata_getAllTags(chars, &count, &tags);
        for (int32_t t = 0; t < count; ++t) {
          ACameraMetadata_const_entry e{};
          if (ACameraMetadata_getConstEntry(chars, tags[t], &e) == ACAMERA_OK) {
            if (t) o << ",";
            appendEntry(o, e);
          }
        }
        ACameraMetadata_free(chars);
      }
      o << "]}";
    }
    ACameraManager_deleteCameraIdList(ids);
  }
  o << "],\"camera_id_list_status\":" << st << "}";
  ACameraManager_delete(manager);
  FILE* f = std::fopen(outJsonPath.c_str(), "w");
  if (f == nullptr) return ML2REC_ERR_IO;
  const std::string s = o.str();
  std::fwrite(s.data(), 1, s.size(), f);
  std::fclose(f);
  return ML2REC_OK;
}

}  // namespace ml2rec
