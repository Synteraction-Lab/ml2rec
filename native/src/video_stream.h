// An RGB video stream: H.265 frames as VRS image/video records with Aria's image layouts.
#pragma once

#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "layouts.h"
#include "recordable.h"
#include "xr_reader.h"

namespace ml2rec {

// Everything known about a frame at capture time. Kept until its encoded output appears.
struct FrameMeta {
  int64_t captureTNs = 0;
  layout::CaptureTimeSource captureTimeSource = layout::CaptureTimeSource::kCaller;
  int64_t captureMlTimeNs = 0;
  int64_t rawTimeNs = 0;
  int64_t arrivalTNs = 0;
  uint64_t frameNumber = 0;
  double exposureS = layout::kNaN;
  double gain = layout::kNaN;
  bool intrinsicsValid = false;
  float intrinsics[12] = {};
  bool poseValid = false;
  Vec3f position;
  Quatf orientation;
};

// ML2's Camera2 ids: 1 is the CV stream, 3 the mixed reality composite.
constexpr uint32_t camera2Id(uint32_t kind) { return kind == ML2REC_VIDEO_RGB_MR ? 3 : 1; }

class VideoPipeline;  // Android: encoder and, for Camera2, the camera.

class VideoStream : public StreamBase {
 public:
  using BacklogFn = std::function<uint64_t()>;

  VideoStream(const ml2rec_video_config& config, BacklogFn backlog);
  ~VideoStream() override;

  int start() override;
  void stop() override;

  uint32_t source() const { return source_; }
  // Raw frames from the caller (MLCamera path). Camera thread; safe against a concurrent stop().
  int submitFrame(const ml2rec_image_frame& frame);
  // One encoded frame. Called by one thread at a time (the encoder's drain thread, or the caller).
  int writeEncoded(const uint8_t* data, size_t size, bool keyframe, int64_t ptsUs,
                   const FrameMeta& meta);
  // An encoded frame that will not be written. The frames after it were encoded against it, so none
  // is written until the next keyframe, which is requested from the encoder. The same thread.
  void encodedFrameLost();
  // The codec's parameter sets, prepended to any keyframe that lacks them.
  void setCodecConfig(const uint8_t* data, size_t size);
  void setEncoderName(const std::string& name) { encoderName_ = name; }

  const ml2rec_video_config& config() const { return cfg_; }
  const std::string& twinDir() const { return twinDir_; }

 protected:
  const vrs::Record* createConfigurationRecord() override;

 private:
  int dropEncoded(int status);
  bool startsWithParameterSets(const uint8_t* data, size_t size) const;

  ml2rec_video_config cfg_;
  uint32_t source_;
  std::string twinDir_;
  std::string encoderName_;
  BacklogFn backlog_;
  layout::ImageConfig config_;
  layout::ImageData data_;
  std::vector<uint8_t> codecConfig_;
  double keyFrameTimeS_ = -1;
  uint32_t keyFrameIndex_ = 0;
  int64_t lastPtsUs_ = -1;
  bool syncRequested_ = false;
  std::unique_ptr<VideoPipeline> pipeline_;
  std::mutex submitMutex_;  // held while a raw frame is in the pipeline, and by stop()
};

// Above this many bytes waiting in the VRS writer, video frames are dropped rather than queued.
constexpr uint64_t kMaxWriterBacklogBytes = 256ull << 20;

}  // namespace ml2rec
