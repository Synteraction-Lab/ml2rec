#include "video_config.h"

#include <cmath>
#include <stdexcept>

namespace ml2rec {
namespace {

// The encoder's target when the config gives none: 10 Mb/s at 1440x1080 and 30 fps, scaled with the pixel rate.
constexpr double kDefaultBitsPerPixel = 10e6 / (1440.0 * 1080.0 * 30.0);

}  // namespace

VideoConfig VideoConfig::read(VideoKind kind, ConfigPart& part) {
  VideoConfig c;
  c.kind = kind;
  // Not an option of the registry: for callers of the C API that bring their own frames.
  if (part.has("source")) {
    c.source = static_cast<VideoSource>(part.choice("source", {"camera2", "buffer", "encoded"}));
  }
  c.width = part.integer("width", 16, 4096);
  c.height = part.integer("height", 16, 4096);
  c.fps = static_cast<float>(part.number("fps", 1, 60));
  // On ML2, H.265 up to 40 Mb/s is exact; at 80 the encoder's rate control breaks down.
  c.bitrateBps = part.integer("bitrate_bps", 0, 80000000);
  c.keyframeIntervalFrames = part.integer("keyframe_interval_frames", 0, 1000);
  if (kind == VideoKind::kRgbCv) {
    c.liveFrameIntervalFrames = part.integer("live_frame_interval_frames", 0, 60);
    if (c.liveFrameIntervalFrames > 0 && c.source != VideoSource::kCamera2) {
      throw std::invalid_argument(
          "streams.rgb_cv.live_frame_interval_frames: live frames come from the camera, not the caller");
    }
  }
  if (kind == VideoKind::kRgbMr) {
    c.mrCaptureMode =
        static_cast<uint8_t>(part.choice("capture_mode", {"mixed_reality", "virtual_only", "camera_only"}));
  }
  if (c.bitrateBps == 0 && c.source != VideoSource::kEncoded) {
    c.bitrateBps = static_cast<uint32_t>(
        std::llround(static_cast<double>(c.width) * c.height * c.fps * kDefaultBitsPerPixel));
  }
  return c;
}

}  // namespace ml2rec
