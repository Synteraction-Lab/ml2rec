// The C ABI. Every entry point catches everything: no exception crosses into C#.
#include <exception>
#include <string>

#include "clock.h"
#include "ml2rec/ml2rec.h"
#include "session.h"
#include "xr_reader.h"

#if defined(ML2REC_ANDROID_PIPELINE)
#include "android/probes.h"
#endif

struct ml2rec_session {
  ml2rec::Session impl;
};

namespace {

thread_local std::string gLastError;

template <typename F>
int32_t guarded(const char* what, F&& f) {
  try {
    return f();
  } catch (const std::exception& e) {
    gLastError = std::string(what) + ": " + e.what();
  } catch (...) {
    gLastError = std::string(what) + ": unknown exception";
  }
  return ML2REC_ERR_INTERNAL;
}

}  // namespace

extern "C" {

ML2REC_API uint32_t ml2rec_abi_version(void) { return ML2REC_ABI_VERSION; }
ML2REC_API const char* ml2rec_version_string(void) { return "0.0.1-dev"; }
ML2REC_API const char* ml2rec_last_error(void) { return gLastError.c_str(); }

ML2REC_API uint32_t ml2rec_struct_size(uint32_t id) {
  switch (id) {
    case ML2REC_STRUCT_VIDEO_CONFIG:
      return sizeof(ml2rec_video_config);
    case ML2REC_STRUCT_IMAGE_FRAME:
      return sizeof(ml2rec_image_frame);
    case ML2REC_STRUCT_ENCODED_FRAME:
      return sizeof(ml2rec_encoded_frame);
    case ML2REC_STRUCT_FRAME_INPUT:
      return sizeof(ml2rec_frame_input);
    case ML2REC_STRUCT_STREAM_STATS:
      return sizeof(ml2rec_stream_stats);
    case ML2REC_STRUCT_XR_HANDLES:
      return sizeof(ml2rec_xr_handles);
    case ML2REC_STRUCT_DUMMY_CONFIG:
      return sizeof(ml2rec_dummy_config);
    default:
      return 0;
  }
}

ML2REC_API int64_t ml2rec_clock_monotonic_ns(void) { return ml2rec::monotonicNs(); }
ML2REC_API int64_t ml2rec_clock_boottime_ns(void) { return ml2rec::boottimeNs(); }
ML2REC_API int64_t ml2rec_clock_realtime_ns(void) { return ml2rec::realtimeNs(); }

ML2REC_API void* ml2rec_xr_hook_get_instance_proc_addr(void* runtime) {
  try {
    return ml2rec::XrReader::get().hookGetInstanceProcAddr(runtime);
  } catch (...) {
    return runtime;
  }
}

ML2REC_API int32_t ml2rec_xr_set_handles(const ml2rec_xr_handles* h) {
  if (h == nullptr) return ML2REC_ERR_INVALID_ARG;
  return guarded("xr_set_handles", [&] {
    return ml2rec::XrReader::get().setHandles(h->instance, h->session, h->app_space);
  });
}

ML2REC_API int32_t ml2rec_xr_predicted_display_time(int64_t* outXr, int64_t* outTNs) {
  return guarded("xr_predicted_display_time", [&] {
    auto& xr = ml2rec::XrReader::get();
    const int64_t t = xr.predictedDisplayXrTime();
    if (outXr) *outXr = t;
    if (outTNs) *outTNs = t > 0 ? xr.xrTimeToMonotonicNs(t) : 0;
    return ML2REC_OK;
  });
}

ML2REC_API int32_t ml2rec_session_create(ml2rec_session** out) {
  if (out == nullptr) return ML2REC_ERR_INVALID_ARG;
  return guarded("session_create", [&] {
    *out = new ml2rec_session();
    return ML2REC_OK;
  });
}

ML2REC_API void ml2rec_session_destroy(ml2rec_session* s) {
  try {
    delete s;
  } catch (...) {
  }
}

ML2REC_API int32_t ml2rec_session_set_tag(ml2rec_session* s, const char* key, const char* value) {
  if (s == nullptr || key == nullptr || value == nullptr) return ML2REC_ERR_INVALID_ARG;
  return guarded("session_set_tag", [&] { return s->impl.setTag(key, value); });
}

ML2REC_API int32_t ml2rec_session_enable_xr_streams(ml2rec_session* s, uint32_t flags) {
  if (s == nullptr) return ML2REC_ERR_INVALID_ARG;
  return guarded("session_enable_xr_streams", [&] { return s->impl.enableXrStreams(flags); });
}

ML2REC_API int32_t ml2rec_session_add_video(ml2rec_session* s, const ml2rec_video_config* c,
                                            int32_t* out) {
  if (s == nullptr || c == nullptr || out == nullptr) return ML2REC_ERR_INVALID_ARG;
  return guarded("session_add_video", [&] { return s->impl.addVideo(*c, out); });
}

ML2REC_API int32_t ml2rec_session_add_dummy(ml2rec_session* s, const ml2rec_dummy_config* c,
                                            int32_t* out) {
  if (s == nullptr || c == nullptr || out == nullptr) return ML2REC_ERR_INVALID_ARG;
  return guarded("session_add_dummy", [&] { return s->impl.addDummy(*c, out); });
}

ML2REC_API int32_t ml2rec_session_start(ml2rec_session* s, const char* path) {
  if (s == nullptr || path == nullptr) return ML2REC_ERR_INVALID_ARG;
  return guarded("session_start", [&] { return s->impl.start(path); });
}

ML2REC_API int32_t ml2rec_session_stop(ml2rec_session* s) {
  if (s == nullptr) return ML2REC_ERR_INVALID_ARG;
  return guarded("session_stop", [&] { return s->impl.stop(); });
}

ML2REC_API int32_t ml2rec_session_write_frame(ml2rec_session* s, const ml2rec_frame_input* in) {
  if (s == nullptr || in == nullptr) return ML2REC_ERR_INVALID_ARG;
  return guarded("session_write_frame", [&] { return s->impl.writeFrame(*in); });
}

ML2REC_API int32_t ml2rec_video_submit_frame(ml2rec_session* s, int32_t stream,
                                             const ml2rec_image_frame* f) {
  if (s == nullptr || f == nullptr) return ML2REC_ERR_INVALID_ARG;
  return guarded("video_submit_frame", [&] { return s->impl.submitFrame(stream, *f); });
}

ML2REC_API int32_t ml2rec_video_write_encoded(ml2rec_session* s, int32_t stream,
                                              const ml2rec_encoded_frame* f) {
  if (s == nullptr || f == nullptr) return ML2REC_ERR_INVALID_ARG;
  return guarded("video_write_encoded", [&] { return s->impl.writeEncoded(stream, *f); });
}

ML2REC_API int32_t ml2rec_session_stream_count(ml2rec_session* s) {
  if (s == nullptr) return 0;
  return s->impl.streamCount();
}

ML2REC_API int32_t ml2rec_session_stream_label(ml2rec_session* s, int32_t stream, char* out,
                                               uint32_t capacity) {
  if (s == nullptr || out == nullptr) return ML2REC_ERR_INVALID_ARG;
  return guarded("session_stream_label",
                 [&] { return s->impl.streamLabel(stream, out, capacity); });
}

ML2REC_API int32_t ml2rec_session_get_stats(ml2rec_session* s, int32_t stream,
                                            ml2rec_stream_stats* out) {
  if (s == nullptr || out == nullptr) return ML2REC_ERR_INVALID_ARG;
  return guarded("session_get_stats", [&] { return s->impl.stats(stream, out); });
}

ML2REC_API int32_t ml2rec_probe_encoders(const char* outDir) {
#if defined(ML2REC_ANDROID_PIPELINE)
  if (outDir == nullptr) return ML2REC_ERR_INVALID_ARG;
  return guarded("probe_encoders", [&] { return ml2rec::probeEncoders(outDir); });
#else
  return ML2REC_ERR_UNSUPPORTED;
#endif
}

ML2REC_API int32_t ml2rec_probe_camera2(const char* outJson) {
#if defined(ML2REC_ANDROID_PIPELINE)
  if (outJson == nullptr) return ML2REC_ERR_INVALID_ARG;
  return guarded("probe_camera2", [&] { return ml2rec::probeCamera2(outJson); });
#else
  return ML2REC_ERR_UNSUPPORTED;
#endif
}

}  // extern "C"
