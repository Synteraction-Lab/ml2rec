// Camera2 NDK capture into the encoder's input surface, with Magic Leap's vendor tags for the
// centre-of-exposure time and per-frame intrinsics.
#pragma once

#include <camera/NdkCameraCaptureSession.h>
#include <camera/NdkCameraDevice.h>
#include <camera/NdkCameraManager.h>
#include <media/NdkImageReader.h>

#include <atomic>
#include <cstdint>

#include "ml2rec/ml2rec.h"

namespace ml2rec {

class VideoPipeline;

// Magic Leap vendor tags (ml_camera_vendor_tags.h, Magic Leap C SDK 1.12).
constexpr uint32_t kTagCvMlTimeTimestamps = 0x8000000B;  // int64[4], ids 0 and 1
constexpr uint32_t kTagCvIntrinsics = 0x8000001C;        // float[n * 12]
constexpr uint32_t kTagMrCaptureMode = 0x80000105;       // uint8, id 3
constexpr uint32_t kTagMrMlTimeTimestamps = 0x80000106;  // int64[4], id 3
constexpr uint32_t kTagMrIntrinsics = 0x80000113;        // float[n * 12], id 3

class Camera2Source {
 public:
  Camera2Source(VideoPipeline& pipeline, const ml2rec_video_config& config);
  ~Camera2Source();

  // Opens the camera and starts a repeating request into `encoderSurface` (and a CPU tap for
  // twin frames when `withTap`).
  int start(ANativeWindow* encoderSurface, bool withTap);
  void stop();

 private:
  static void onCaptureCompleted(void* ctx, ACameraCaptureSession*, ACaptureRequest*,
                                 const ACameraMetadata* result);
  static void onCaptureFailed(void* ctx, ACameraCaptureSession*, ACaptureRequest*,
                              ACameraCaptureFailure*);
  static void onBufferLost(void* ctx, ACameraCaptureSession*, ACaptureRequest*, ANativeWindow*,
                           int64_t);
  static void onImage(void* ctx, AImageReader* reader);
  void handleResult(const ACameraMetadata* result);

  VideoPipeline& pipeline_;
  ml2rec_video_config cfg_;
  bool mr_;
  ACameraManager* manager_ = nullptr;
  ACameraDevice* device_ = nullptr;
  ACaptureSessionOutputContainer* outputs_ = nullptr;
  ACaptureSessionOutput* encoderOutput_ = nullptr;
  ACaptureSessionOutput* tapOutput_ = nullptr;
  ACameraOutputTarget* encoderTarget_ = nullptr;
  ACameraOutputTarget* tapTarget_ = nullptr;
  ACaptureRequest* request_ = nullptr;
  ACameraCaptureSession* session_ = nullptr;
  AImageReader* tap_ = nullptr;
  ANativeWindow* tapWindow_ = nullptr;
  std::atomic<uint64_t> tapCount_{0};
  int32_t timestampSource_ = 0;  // ACAMERA_SENSOR_INFO_TIMESTAMP_SOURCE
  ACameraDevice_StateCallbacks deviceCallbacks_{};
  ACameraCaptureSession_stateCallbacks sessionCallbacks_{};
  ACameraCaptureSession_captureCallbacks captureCallbacks_{};
};

}  // namespace ml2rec
