// Camera2 NDK capture into the encoder's input surface, with Magic Leap's vendor tags for the
// centre-of-exposure time and per-frame intrinsics.
#include <camera/NdkCameraCaptureSession.h>
#include <camera/NdkCameraDevice.h>
#include <camera/NdkCameraManager.h>
#include <camera/NdkCameraMetadataTags.h>
#include <media/NdkImage.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>

#include "clock.h"
#include "logging.h"
#include "ml_time.h"
#include "ml2rec/ml2rec.h"
#include "video_platform.h"

namespace ml2rec {
namespace {

// Magic Leap vendor tags (ml_camera_vendor_tags.h, Magic Leap C SDK 1.12).
constexpr uint32_t kTagCvMlTimeTimestamps = 0x8000000B;  // int64[4], ids 0 and 1
constexpr uint32_t kTagCvIntrinsics = 0x8000001C;        // float[n * 12]
constexpr uint32_t kTagMrCaptureMode = 0x80000105;       // uint8, id 3
constexpr uint32_t kTagMrMlTimeTimestamps = 0x80000106;  // int64[4], id 3
constexpr uint32_t kTagMrIntrinsics = 0x80000113;        // float[n * 12], id 3

class Camera2Source : public Camera {
 public:
  Camera2Source(CameraListener& listener, const ml2rec_video_config& config);
  ~Camera2Source() override;

  // The surface is an ANativeWindow.
  int start(void* encoderSurface) override;
  void stop() override;

 private:
  static void onCaptureCompleted(void* ctx, ACameraCaptureSession*, ACaptureRequest*,
                                 const ACameraMetadata* result);
  static void onCaptureFailed(void* ctx, ACameraCaptureSession*, ACaptureRequest*,
                              ACameraCaptureFailure*);
  void handleResult(const ACameraMetadata* result);

  CameraListener& listener_;
  ml2rec_video_config cfg_;
  bool mr_;
  ACameraManager* manager_ = nullptr;
  ACameraDevice* device_ = nullptr;
  ACaptureSessionOutputContainer* outputs_ = nullptr;
  ACaptureSessionOutput* encoderOutput_ = nullptr;
  ACameraOutputTarget* encoderTarget_ = nullptr;
  ACaptureRequest* request_ = nullptr;
  ACameraCaptureSession* session_ = nullptr;

  int32_t timestampSource_ = 0;  // ACAMERA_SENSOR_INFO_TIMESTAMP_SOURCE
  ACameraDevice_StateCallbacks deviceCallbacks_{};
  ACameraCaptureSession_stateCallbacks sessionCallbacks_{};
  ACameraCaptureSession_captureCallbacks captureCallbacks_{};
};

// Whether the metadata has at least `count` values for the tag.
bool find(const ACameraMetadata* metadata, uint32_t tag, uint32_t count,
          ACameraMetadata_const_entry* out) {
  return ACameraMetadata_getConstEntry(metadata, tag, out) == ACAMERA_OK && out->count >= count;
}

}  // namespace

std::unique_ptr<Camera> createCamera(CameraListener& listener, const ml2rec_video_config& config) {
  return std::make_unique<Camera2Source>(listener, config);
}

Camera2Source::Camera2Source(CameraListener& listener, const ml2rec_video_config& config)
    : listener_(listener), cfg_(config), mr_(config.kind == ML2REC_VIDEO_RGB_MR) {}

Camera2Source::~Camera2Source() { stop(); }

int Camera2Source::start(void* surface) {
  auto* encoderSurface = static_cast<ANativeWindow*>(surface);
  // Cameras are opened on their own threads, one at a time.
  static std::mutex openMutex;
  std::lock_guard<std::mutex> openLock(openMutex);
  const std::string id = std::to_string(camera2Id(cfg_.kind));
  manager_ = ACameraManager_create();
  ACameraMetadata* chars = nullptr;
  if (ACameraManager_getCameraCharacteristics(manager_, id.c_str(), &chars) == ACAMERA_OK) {
    ACameraMetadata_const_entry e{};
    if (find(chars, ACAMERA_SENSOR_INFO_TIMESTAMP_SOURCE, 1, &e)) {
      timestampSource_ = e.data.u8[0];
    }
    ACameraMetadata_free(chars);
  }
  deviceCallbacks_.context = this;
  deviceCallbacks_.onDisconnected = [](void* ctx, ACameraDevice*) {
    LOGW("camera disconnected");
    static_cast<Camera2Source*>(ctx)->listener_.onCameraFailed();
  };
  deviceCallbacks_.onError = [](void* ctx, ACameraDevice*, int error) {
    LOGW("camera error %d", error);
    static_cast<Camera2Source*>(ctx)->listener_.onCameraFailed();
  };
  camera_status_t st = ACameraManager_openCamera(manager_, id.c_str(), &deviceCallbacks_, &device_);
  if (st != ACAMERA_OK) {
    LOGW("openCamera(%s) failed: %d", id.c_str(), st);
    return ML2REC_ERR_DEVICE;
  }
  ACaptureSessionOutputContainer_create(&outputs_);
  ACaptureSessionOutput_create(encoderSurface, &encoderOutput_);
  ACaptureSessionOutputContainer_add(outputs_, encoderOutput_);
  ACameraOutputTarget_create(encoderSurface, &encoderTarget_);
  st = ACameraDevice_createCaptureRequest(device_, TEMPLATE_RECORD, &request_);
  if (st != ACAMERA_OK) {
    LOGW("createCaptureRequest failed: %d", st);
    return ML2REC_ERR_DEVICE;
  }
  ACaptureRequest_addTarget(request_, encoderTarget_);
  const int32_t fps = static_cast<int32_t>(std::lround(cfg_.fps));
  const int32_t range[2] = {fps, fps};
  ACaptureRequest_setEntry_i32(request_, ACAMERA_CONTROL_AE_TARGET_FPS_RANGE, 2, range);
  if (mr_) {
    const uint8_t mode = static_cast<uint8_t>(cfg_.mr_capture_mode);
    const camera_status_t ms = ACaptureRequest_setEntry_u8(request_, kTagMrCaptureMode, 1, &mode);
    if (ms != ACAMERA_OK) {
      LOGW("setting the MR capture mode failed: %d", ms);
      return ML2REC_ERR_DEVICE;  // the camera would record its default composition
    }
  }
  sessionCallbacks_.context = this;
  sessionCallbacks_.onClosed = [](void*, ACameraCaptureSession*) {};
  sessionCallbacks_.onReady = [](void*, ACameraCaptureSession*) {};
  sessionCallbacks_.onActive = [](void*, ACameraCaptureSession*) {};
  st = ACameraDevice_createCaptureSession(device_, outputs_, &sessionCallbacks_, &session_);
  if (st != ACAMERA_OK) {
    LOGW("createCaptureSession failed: %d", st);
    return ML2REC_ERR_DEVICE;
  }
  captureCallbacks_.context = this;
  captureCallbacks_.onCaptureCompleted = &Camera2Source::onCaptureCompleted;
  captureCallbacks_.onCaptureFailed = &Camera2Source::onCaptureFailed;
  // A lost buffer needs no callback: its capture result still arrives and counts the frame, which
  // is dropped when the encoder never produces it.
  int sequence = 0;
  st = ACameraCaptureSession_setRepeatingRequest(session_, &captureCallbacks_, 1, &request_,
                                                 &sequence);
  if (st != ACAMERA_OK) {
    LOGW("setRepeatingRequest failed: %d", st);
    return ML2REC_ERR_DEVICE;
  }
  LOGI("camera %s streaming %ux%u at %d fps (timestamp source %d)", id.c_str(), cfg_.width,
       cfg_.height, fps, timestampSource_);
  return ML2REC_OK;
}

void Camera2Source::stop() {
  if (session_ != nullptr) {
    // Close at once. A wait here for frames in flight, to save the video's last frame, timed out,
    // and one run then hung while closing the mixed reality camera.
    ACameraCaptureSession_stopRepeating(session_);
    ACameraCaptureSession_close(session_);
    session_ = nullptr;
  }
  if (device_ != nullptr) {
    ACameraDevice_close(device_);
    device_ = nullptr;
  }
  if (request_ != nullptr) {
    ACaptureRequest_free(request_);
    request_ = nullptr;
  }
  if (encoderTarget_ != nullptr) {
    ACameraOutputTarget_free(encoderTarget_);
    encoderTarget_ = nullptr;
  }
  if (encoderOutput_ != nullptr) {
    ACaptureSessionOutput_free(encoderOutput_);
    encoderOutput_ = nullptr;
  }
  if (outputs_ != nullptr) {
    ACaptureSessionOutputContainer_free(outputs_);
    outputs_ = nullptr;
  }
  if (manager_ != nullptr) {
    ACameraManager_delete(manager_);
    manager_ = nullptr;
  }
}

void Camera2Source::onCaptureCompleted(void* ctx, ACameraCaptureSession*, ACaptureRequest*,
                                       const ACameraMetadata* result) {
  static_cast<Camera2Source*>(ctx)->handleResult(result);
}

void Camera2Source::onCaptureFailed(void* ctx, ACameraCaptureSession*, ACaptureRequest*,
                                    ACameraCaptureFailure*) {
  static_cast<Camera2Source*>(ctx)->listener_.onCaptureLost();
}

void Camera2Source::handleResult(const ACameraMetadata* result) {
  ACameraMetadata_const_entry e{};
  int64_t sensorTs = 0;
  if (find(result, ACAMERA_SENSOR_TIMESTAMP, 1, &e)) {
    sensorTs = e.data.i64[0];
  }
  if (sensorTs == 0) {
    listener_.onCaptureLost();
    return;
  }
  FrameMeta meta;
  meta.rawTimeNs = sensorTs;
  meta.arrivalTNs = monotonicNs();
  if (find(result, ACAMERA_SYNC_FRAME_NUMBER, 1, &e)) {
    meta.frameNumber = static_cast<uint64_t>(e.data.i64[0]);
  }
  if (find(result, ACAMERA_SENSOR_EXPOSURE_TIME, 1, &e)) {
    meta.exposureS = static_cast<double>(e.data.i64[0]) * 1e-9;
  }
  if (find(result, ACAMERA_SENSOR_SENSITIVITY, 1, &e)) {
    meta.gain = static_cast<double>(e.data.i32[0]) / 100.0;  // ISO 100 = gain 1
  }
  // [StartOfFrameTransfer, CentreOfExposure, EndOfFrameTransfer, ExternalCameraSync] in MLTime.
  int64_t centreMlTime = 0;
  if (find(result, mr_ ? kTagMrMlTimeTimestamps : kTagCvMlTimeTimestamps, 2, &e)) {
    centreMlTime = e.data.i64[1];
  }
  if (centreMlTime > 0) {
    meta.captureTNs = mlTimeToMonotonicNs(centreMlTime);
    meta.captureTimeSource = layout::CaptureTimeSource::kCentreOfExposure;
    meta.captureMlTimeNs = centreMlTime;
    meta.poseValid = rgbCameraPose(centreMlTime, &meta.position, &meta.orientation);
  }
  if (meta.captureTNs == 0) {
    // No vendor time: the sensor timestamp, BOOTTIME-based when the source is REALTIME.
    meta.captureTimeSource = layout::CaptureTimeSource::kSensorTimestamp;
    meta.captureMlTimeNs = 0;
    meta.captureTNs = timestampSource_ == ACAMERA_SENSOR_INFO_TIMESTAMP_SOURCE_REALTIME
                          ? boottimeToMonotonicNs(sensorTs)
                          : sensorTs;
  }
  if (find(result, mr_ ? kTagMrIntrinsics : kTagCvIntrinsics, 12, &e)) {
    // One set of 12 per configured stream; pick the one matching our size.
    for (size_t i = 0; i < e.count / 12; ++i) {
      const float* set = e.data.f + i * 12;
      if (std::lround(set[0]) == static_cast<long>(cfg_.width) &&
          std::lround(set[1]) == static_cast<long>(cfg_.height)) {
        std::memcpy(meta.intrinsics, set, sizeof(meta.intrinsics));
        meta.intrinsicsValid = true;
        break;
      }
    }
  }
  listener_.onCaptureResult(sensorTs / 1000, meta);
}

}  // namespace ml2rec
