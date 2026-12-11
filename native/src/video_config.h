// What a video stream is configured with.
#pragma once

#include <cstdint>

#include "config.h"

namespace ml2rec {

enum class VideoKind { kRgbCv, kRgbMr };

enum class VideoSource {
  kCamera2,        // the core opens the camera through Camera2 and feeds the encoder's input surface
  kBuffer,         // the caller submits raw frames (ml2rec_video_submit_frame); the core encodes them
  kEncoded,        // the caller writes encoded frames (ml2rec_video_write_encoded)
  kCamera2Fanout,  // CV camera into an AImageReader feeding LiveFrameRing and a buffer-input encoder
};

inline bool isCamera2Source(VideoSource source) {
  return source == VideoSource::kCamera2 || source == VideoSource::kCamera2Fanout;
}

struct VideoConfig {
  VideoKind kind = VideoKind::kRgbCv;
  VideoSource source = VideoSource::kCamera2;
  uint32_t width = 0;
  uint32_t height = 0;
  float fps = 0;
  uint32_t bitrateBps = 0;              // 0 for frames the caller encoded
  uint32_t keyframeIntervalFrames = 0;  // 0: one second
  uint8_t mrCaptureMode = 0;            // Magic Leap's: 0 mixed reality, 1 virtual only, 2 camera only
  uint32_t liveFrameIntervalFrames = 0;  // CV: every that-many-th frame for the app; 0: none

  static VideoConfig read(VideoKind kind, ConfigPart& part);
};

}  // namespace ml2rec
