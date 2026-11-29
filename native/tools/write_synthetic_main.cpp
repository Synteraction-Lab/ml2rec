// Writes a synthetic recording on the host: gaze, gaze behaviour and head pose from a fake
// OpenXR runtime at 60 Hz.
//
// usage: ml2rec_write_synthetic out.vrs seconds
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

#include "ml2rec/ml2rec.h"
#include "../tests/fake_openxr.h"

namespace {

int check(int status, const char* what) {
  if (status != ML2REC_OK) {
    std::fprintf(stderr, "%s failed: %d %s\n", what, status, ml2rec_last_error());
    std::exit(1);
  }
  return status;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 3) {
    std::fprintf(stderr, "usage: %s out.vrs seconds\n", argv[0]);
    return 2;
  }
  const double durationS = std::strtod(argv[2], nullptr);
  PFN_xrWaitFrame waitFrame = fake_xr::install();

  ml2rec_session* s = nullptr;
  check(ml2rec_session_create(&s), "create");
  check(ml2rec_session_set_tag(s, "app", "ml2rec_write_synthetic"), "tag");
  check(ml2rec_session_enable_xr_streams(s, ML2REC_XR_EYE_GAZE | ML2REC_XR_GAZE_BEHAVIOR |
                                                ML2REC_XR_HEAD_POSE | ML2REC_XR_TIME_PAIRS),
        "xr");
  check(ml2rec_session_start(s, argv[1]), "start");

  // 60 Hz frames.
  const int64_t t0 = ml2rec_clock_monotonic_ns();
  const double frameS = 1.0 / 60.0;
  for (int64_t i = 0; i * frameS < durationS; ++i) {
    const int64_t now = t0 + static_cast<int64_t>(i * frameS * 1e9);
    const int64_t wait = now - ml2rec_clock_monotonic_ns();
    if (wait > 0) std::this_thread::sleep_for(std::chrono::nanoseconds(wait));
    fake_xr::gDisplayTime = now + 30000000 + fake_xr::kXrOffsetNs;  // display 30 ms ahead
    XrFrameState state{XR_TYPE_FRAME_STATE};
    waitFrame(reinterpret_cast<XrSession>(0x2), nullptr, &state);
    ml2rec_frame_input in{};
    in.unity_frame_count = i;
    in.unity_realtime_s = static_cast<double>(now - t0) * 1e-9;
    in.unity_delta_time_s = static_cast<float>(frameS);
    check(ml2rec_session_write_frame(s, &in), "write frame");
  }
  check(ml2rec_session_stop(s), "stop");
  ml2rec_session_destroy(s);
  std::printf("wrote %s\n", argv[1]);
  return 0;
}
