// Writes a synthetic recording on the host: gaze, gaze behaviour and head pose from a fake
// OpenXR runtime at 60 Hz, plus one or two pre-encoded video streams. The video input is a
// packet file: repeated [uint32 size][uint8 keyframe][size bytes], one encoded frame each.
//
// usage: ml2rec_write_synthetic out.vrs packets.bin fps [packets_mr.bin]
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <thread>
#include <vector>

#include "ml2rec/ml2rec.h"
#include "../tests/fake_openxr.h"

namespace {

struct Packet {
  std::vector<uint8_t> data;
  bool key;
};

std::vector<Packet> readPackets(const char* path) {
  std::vector<Packet> out;
  std::ifstream in(path, std::ios::binary);
  while (in) {
    uint32_t size = 0;
    uint8_t key = 0;
    if (!in.read(reinterpret_cast<char*>(&size), 4) || !in.read(reinterpret_cast<char*>(&key), 1)) {
      break;
    }
    Packet p{std::vector<uint8_t>(size), key != 0};
    in.read(reinterpret_cast<char*>(p.data.data()), size);
    out.push_back(std::move(p));
  }
  return out;
}

int check(int status, const char* what) {
  if (status != ML2REC_OK) {
    std::fprintf(stderr, "%s failed: %d %s\n", what, status, ml2rec_last_error());
    std::exit(1);
  }
  return status;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 4) {
    std::fprintf(stderr, "usage: %s out.vrs packets.bin fps [packets_mr.bin]\n", argv[0]);
    return 2;
  }
  const std::vector<Packet> cv = readPackets(argv[2]);
  const std::vector<Packet> mr = argc > 4 ? readPackets(argv[4]) : std::vector<Packet>{};
  const float fps = std::strtof(argv[3], nullptr);
  PFN_xrWaitFrame waitFrame = fake_xr::install();

  ml2rec_session* s = nullptr;
  check(ml2rec_session_create(&s), "create");
  check(ml2rec_session_set_tag(s, "app", "ml2rec_write_synthetic"), "tag");
  // ML2REC_SYNTH_NO_GAZE=1 leaves the gaze streams out (projectaria_tools compatibility checks).
  const bool noGaze = std::getenv("ML2REC_SYNTH_NO_GAZE") != nullptr;
  uint32_t xrFlags = ML2REC_XR_HEAD_POSE | ML2REC_XR_TIME_PAIRS;
  if (!noGaze) xrFlags |= ML2REC_XR_EYE_GAZE | ML2REC_XR_GAZE_BEHAVIOR;
  check(ml2rec_session_enable_xr_streams(s, xrFlags), "xr");
  ml2rec_video_config vc{};
  vc.kind = ML2REC_VIDEO_RGB_CV;
  vc.source = ML2REC_SOURCE_ENCODED;
  vc.codec = ML2REC_CODEC_H265;
  vc.width = 640;
  vc.height = 480;
  vc.fps = fps;
  int32_t cvStream = -1, mrStream = -1;
  check(ml2rec_session_add_video(s, &vc, &cvStream), "add cv");
  if (!mr.empty()) {
    vc.kind = ML2REC_VIDEO_RGB_MR;
    check(ml2rec_session_add_video(s, &vc, &mrStream), "add mr");
  }
  check(ml2rec_session_start(s, argv[1]), "start");

  // 60 Hz frames; video frames at fps, stamped on the same clock.
  const int64_t t0 = ml2rec_clock_monotonic_ns();
  const double frameS = 1.0 / 60.0;
  const double durationS = cv.size() / fps;
  size_t nextVideo = 0;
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
    while (nextVideo < cv.size() && t0 + static_cast<int64_t>(nextVideo / fps * 1e9) <= now) {
      ml2rec_encoded_frame f{};
      f.capture_t_ns = t0 + static_cast<int64_t>(nextVideo / fps * 1e9);
      f.raw_capture_time_ns = f.capture_t_ns + fake_xr::kXrOffsetNs;
      f.frame_number = nextVideo;
      f.data = cv[nextVideo].data.data();
      f.size = static_cast<uint32_t>(cv[nextVideo].data.size());
      f.is_keyframe = cv[nextVideo].key;
      check(ml2rec_video_write_encoded(s, cvStream, &f), "write cv");
      if (mrStream >= 0 && nextVideo < mr.size()) {
        f.data = mr[nextVideo].data.data();
        f.size = static_cast<uint32_t>(mr[nextVideo].data.size());
        f.is_keyframe = mr[nextVideo].key;
        check(ml2rec_video_write_encoded(s, mrStream, &f), "write mr");
      }
      ++nextVideo;
    }
  }
  check(ml2rec_session_stop(s), "stop");
  ml2rec_session_destroy(s);
  std::printf("wrote %s: %zu video frames\n", argv[1], nextVideo);
  return 0;
}
