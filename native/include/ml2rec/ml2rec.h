/* ml2rec native core: the C ABI that the Unity package calls.
 *
 * Every function returns ML2REC_OK or a negative status, and never lets a C++ exception escape.
 * Structs are plain data, mirrored field by field in C# (unity/.../Native/NativeTypes.cs);
 * ml2rec_struct_size() lets both sides check the layout at start-up.
 *
 * Times are int64 nanoseconds on CLOCK_MONOTONIC ("t_ns") unless a name says otherwise.
 */
#ifndef ML2REC_ML2REC_H_
#define ML2REC_ML2REC_H_

#include <stdint.h>

#if defined(ML2REC_BUILDING)
#define ML2REC_API __attribute__((visibility("default")))
#else
#define ML2REC_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define ML2REC_ABI_VERSION 1

typedef enum ml2rec_status {
  ML2REC_OK = 0,
  ML2REC_ERR_INVALID_ARG = -1,
  ML2REC_ERR_STATE = -2,
  ML2REC_ERR_IO = -3,
  ML2REC_ERR_UNSUPPORTED = -4,
  ML2REC_ERR_DEVICE = -5,
  ML2REC_ERR_INTERNAL = -6,
} ml2rec_status;

typedef struct ml2rec_session ml2rec_session;

/* ---- Library ---------------------------------------------------------------------------- */

ML2REC_API uint32_t ml2rec_abi_version(void);
ML2REC_API const char* ml2rec_version_string(void);
/* Message for the last error on the calling thread; valid until the next call on that thread. */
ML2REC_API const char* ml2rec_last_error(void);

enum ml2rec_struct_id {
  ML2REC_STRUCT_VIDEO_CONFIG = 1,
  ML2REC_STRUCT_IMAGE_FRAME = 2,
  ML2REC_STRUCT_ENCODED_FRAME = 3,
  ML2REC_STRUCT_FRAME_INPUT = 4,
  ML2REC_STRUCT_STREAM_STATS = 5,
  ML2REC_STRUCT_XR_HANDLES = 6,
  ML2REC_STRUCT_DUMMY_CONFIG = 7,
};
ML2REC_API uint32_t ml2rec_struct_size(uint32_t struct_id);

ML2REC_API int64_t ml2rec_clock_monotonic_ns(void);
ML2REC_API int64_t ml2rec_clock_boottime_ns(void);
ML2REC_API int64_t ml2rec_clock_realtime_ns(void);

/* ---- OpenXR hand-over (Android) ---------------------------------------------------------
 * The C# OpenXRFeature hands its handles over so the native core can read the eye tracker and
 * head pose without managed copies. ml2rec_xr_hook_get_instance_proc_addr wraps the runtime's
 * xrGetInstanceProcAddr so the core sees each frame's predicted display time.
 */
typedef struct ml2rec_xr_handles {
  uint64_t instance;
  uint64_t session;
  uint64_t app_space;
  uint64_t reserved;
} ml2rec_xr_handles;

ML2REC_API void* ml2rec_xr_hook_get_instance_proc_addr(void* runtime_get_instance_proc_addr);
ML2REC_API int32_t ml2rec_xr_set_handles(const ml2rec_xr_handles* handles);
/* Latest predicted display time seen by the hook, as XrTime and as t_ns (0 if unknown). */
ML2REC_API int32_t ml2rec_xr_predicted_display_time(int64_t* out_xr_time, int64_t* out_t_ns);

/* ---- Session ------------------------------------------------------------------------------ */

ML2REC_API int32_t ml2rec_session_create(ml2rec_session** out_session);
/* Stops the session first, or waits for a stop on another thread. No other call may be running or
 * follow. */
ML2REC_API void ml2rec_session_destroy(ml2rec_session* session);
/* File tags. Set before start. */
ML2REC_API int32_t ml2rec_session_set_tag(ml2rec_session* s, const char* key, const char* value);

/* Low-rate streams the core reads from OpenXR itself: the head pose on each
 * ml2rec_session_write_frame call, the eye tracker on a polling thread. */
enum ml2rec_xr_stream_flags {
  ML2REC_XR_EYE_GAZE = 1u << 0,
  ML2REC_XR_GAZE_BEHAVIOR = 1u << 1,
  ML2REC_XR_HEAD_POSE = 1u << 2,
  ML2REC_XR_TIME_PAIRS = 1u << 3,
};
ML2REC_API int32_t ml2rec_session_enable_xr_streams(ml2rec_session* s, uint32_t flags);

typedef enum ml2rec_video_kind {
  ML2REC_VIDEO_RGB_CV = 1,
  ML2REC_VIDEO_RGB_MR = 2,
} ml2rec_video_kind;

typedef enum ml2rec_video_source {
  /* The caller writes already-encoded frames (ml2rec_video_write_encoded). Used by host tests. */
  ML2REC_SOURCE_ENCODED = 0,
  /* The caller submits raw frames (ml2rec_video_submit_frame); the core encodes them. */
  ML2REC_SOURCE_BUFFER = 1,
  /* The core opens the camera through Camera2 and feeds the encoder's input surface. */
  ML2REC_SOURCE_CAMERA2 = 2,
} ml2rec_video_source;

typedef enum ml2rec_codec {
  ML2REC_CODEC_H265 = 1,  /* the only one */
} ml2rec_codec;

typedef struct ml2rec_video_config {
  uint32_t kind;          /* ml2rec_video_kind */
  uint32_t source;        /* ml2rec_video_source */
  uint32_t codec;         /* ml2rec_codec */
  uint32_t width;
  uint32_t height;
  uint32_t bitrate_bps;   /* target, up to INT32_MAX; 0: default for the size and rate. On ML2, H.265
                             up to 40 Mb/s is exact; at 80 the encoder's rate control breaks down. */
  float fps;
  uint32_t mr_capture_mode; /* RGB_MR with source CAMERA2: 0 mixed reality, 1 virtual only, 2 camera
                               only */
  uint32_t twin_every_n;  /* save every Nth source frame as raw NV12 into twin_dir; 0 = off.
                             With source CAMERA2, only for a CV stream without an MR stream. */
  uint32_t keyframe_interval_frames; /* 0: one second */
  const char* label;      /* stream label, for example "rgb_cv" */
  const char* twin_dir;   /* directory for twin frames, or NULL */
} ml2rec_video_config;

ML2REC_API int32_t ml2rec_session_add_video(ml2rec_session* s, const ml2rec_video_config* config,
                                            int32_t* out_stream);

/* A synthetic stream for write-throughput tests: fixed-size records at a fixed rate,
 * generated on a core thread. */
typedef struct ml2rec_dummy_config {
  float rate_hz;
  uint32_t bytes_per_record;
} ml2rec_dummy_config;
ML2REC_API int32_t ml2rec_session_add_dummy(ml2rec_session* s, const ml2rec_dummy_config* config,
                                            int32_t* out_stream);

/* Opens the file, writes configuration records and starts capture threads. */
/* Opens the file and starts the streams. Cameras (source CAMERA2) open in the background: one that
 * cannot be opened shows as ML2REC_STREAM_FAILED in its stats, not in the return value. */
ML2REC_API int32_t ml2rec_session_start(ml2rec_session* s, const char* vrs_path);
/* Stops capture, drains encoders and closes the file. Blocks until the file is closed. */
/* Stops the streams and closes the file. Takes most of a second with cameras. May run on any thread:
 * stop calling write_frame first; submit_frame drops its frames from then on, and get_stats stays
 * valid until destroy. */
ML2REC_API int32_t ml2rec_session_stop(ml2rec_session* s);

/* ---- Per-frame input (one call per Unity frame) ------------------------------------------ */

typedef struct ml2rec_frame_input {
  int64_t unity_frame_count;
  double unity_realtime_s;      /* Time.realtimeSinceStartupAsDouble */
  float unity_delta_time_s;
  float cpu_main_thread_ms;     /* from FrameTimingManager, NaN if unknown */
  float cpu_render_thread_ms;
  float gpu_frame_ms;
  float main_thread_capture_ms; /* time spent in the capture code on the main thread last frame */
  uint32_t reserved0;
  int64_t gc_allocated_bytes;   /* managed allocation counter, for the zero-allocation check */
} ml2rec_frame_input;

/* Reads and writes the head pose, and writes the Unity frame record. Main thread. ML2REC_ERR_IO once
 * a write to the file has failed (checked once a second): every stream is then FAILED, and nothing
 * more is recorded. */
ML2REC_API int32_t ml2rec_session_write_frame(ml2rec_session* s, const ml2rec_frame_input* input);

/* ---- Video input ------------------------------------------------------------------------- */

typedef enum ml2rec_pixel_format {
  ML2REC_PIXEL_YUV_420_888 = 1, /* three planes with row and pixel strides (Android YUV_420_888) */
  ML2REC_PIXEL_NV12 = 2,
} ml2rec_pixel_format;

typedef enum ml2rec_time_source {
  ML2REC_TIME_MONOTONIC = 0,
  ML2REC_TIME_MLTIME = 1,     /* Magic Leap MLTime (== XrTime) */
  ML2REC_TIME_BOOTTIME = 2,
} ml2rec_time_source;

typedef struct ml2rec_image_frame {
  int64_t raw_capture_time_ns;  /* capture time in time_source's clock */
  uint64_t frame_number;
  const uint8_t* plane_data[3];
  uint32_t plane_row_stride[3];
  uint32_t plane_pixel_stride[3];
  uint32_t plane_size[3];
  uint32_t width;
  uint32_t height;
  uint32_t pixel_format;        /* ml2rec_pixel_format */
  uint32_t time_source;         /* ml2rec_time_source */
  uint32_t intrinsics_valid;
  float intrinsics[12];         /* width, height, fx, fy, cx, cy, fov_deg, k1, k2, p1, p2, k3 */
  double exposure_s;            /* NaN if unknown */
  double gain;                  /* NaN if unknown */
} ml2rec_image_frame;

/* Called on the camera's thread. Copies the frame into an encoder input buffer and returns; if
 * none is free the frame is dropped and counted. */
ML2REC_API int32_t ml2rec_video_submit_frame(ml2rec_session* s, int32_t stream,
                                             const ml2rec_image_frame* frame);

typedef struct ml2rec_encoded_frame {
  int64_t capture_t_ns;
  int64_t raw_capture_time_ns;
  uint64_t frame_number;
  const uint8_t* data;          /* Annex-B NAL units; keyframes start with the parameter sets */
  uint32_t size;
  uint32_t is_keyframe;
} ml2rec_encoded_frame;

ML2REC_API int32_t ml2rec_video_write_encoded(ml2rec_session* s, int32_t stream,
                                              const ml2rec_encoded_frame* frame);

/* ---- Health ------------------------------------------------------------------------------ */

typedef enum ml2rec_stream_state {
  ML2REC_STREAM_IDLE = 0,     /* not started, or stopped without a problem */
  ML2REC_STREAM_RUNNING = 1,
  ML2REC_STREAM_FAILED = 2,   /* did not start, or its camera or encoder failed; stays so */
  ML2REC_STREAM_NO_DATA = 3,  /* started, but nothing was written for about 2 s or more */
} ml2rec_stream_state;

typedef struct ml2rec_stream_stats {
  uint64_t frames_in;         /* frames offered by the source */
  uint64_t frames_written;    /* records handed to the file's writer, which writes about 2 s later */
  uint64_t frames_dropped;    /* dropped anywhere (no input buffer, unmatched output, backlog) */
  uint64_t bytes_written;     /* the records' contents, before compression */
  int64_t last_t_ns;
  uint32_t state;             /* ml2rec_stream_state */
  uint32_t reserved0;
} ml2rec_stream_stats;

/* Every stream of the session, indexed 0 to count - 1. The eye, head and housekeeping streams
 * exist once the session has started. */
ML2REC_API int32_t ml2rec_session_stream_count(ml2rec_session* s);
/* Writes the stream's label and a terminating zero. ERR_INVALID_ARG if it does not fit. */
ML2REC_API int32_t ml2rec_session_stream_label(ml2rec_session* s, int32_t stream, char* out,
                                               uint32_t capacity);
ML2REC_API int32_t ml2rec_session_get_stats(ml2rec_session* s, int32_t stream,
                                            ml2rec_stream_stats* out_stats);

/* ---- Device probes ----------------------------------------------------------------------- */

/* Runs the AMD encoder probe and writes a JSON report plus sample streams into out_dir. */
ML2REC_API int32_t ml2rec_probe_encoders(const char* out_dir);
/* Writes Camera2 characteristics for every camera id as JSON. */
ML2REC_API int32_t ml2rec_probe_camera2(const char* out_json_path);

#ifdef __cplusplus
}
#endif

#endif /* ML2REC_ML2REC_H_ */
