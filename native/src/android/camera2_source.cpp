#include "android/camera2_source.h"

#include <android/log.h>
#include <camera/NdkCameraMetadataTags.h>
#include <media/NdkImage.h>

#include <cmath>
#include <cstring>
#include <mutex>
#include <string>

#include "android/ml_perception.h"
#include "android/video_pipeline.h"
#include "clock.h"

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "ml2rec", __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, "ml2rec", __VA_ARGS__)

namespace ml2rec {

Camera2Source::Camera2Source(VideoPipeline& pipeline, const ml2rec_video_config& config)
    : pipeline_(pipeline), cfg_(config), mr_(config.kind == ML2REC_VIDEO_RGB_MR) {}

Camera2Source::~Camera2Source() { stop(); }

int Camera2Source::start(ANativeWindow* encoderSurface, bool withTap) {
  // Cameras are opened on their own threads, one at a time.
  static std::mutex openMutex;
  std::lock_guard<std::mutex> openLock(openMutex);
  const std::string id = std::to_string(camera2Id(cfg_.kind));
  manager_ = ACameraManager_create();
  ACameraMetadata* chars = nullptr;
  if (ACameraManager_getCameraCharacteristics(manager_, id.c_str(), &chars) == ACAMERA_OK) {
    ACameraMetadata_const_entry e{};
    if (ACameraMetadata_getConstEntry(chars, ACAMERA_SENSOR_INFO_TIMESTAMP_SOURCE, &e) ==
            ACAMERA_OK &&
        e.count > 0) {
      timestampSource_ = e.data.u8[0];
    }
    ACameraMetadata_free(chars);
  }
  deviceCallbacks_.context = this;
  deviceCallbacks_.onDisconnected = [](void* ctx, ACameraDevice*) {
    LOGW("camera disconnected");
    static_cast<Camera2Source*>(ctx)->pipeline_.onCameraFailed();
  };
  deviceCallbacks_.onError = [](void* ctx, ACameraDevice*, int error) {
    LOGW("camera error %d", error);
    static_cast<Camera2Source*>(ctx)->pipeline_.onCameraFailed();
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
  if (withTap && !startTap()) {
    LOGW("twin frames are off: the tap camera did not start");
    stopTap();  // the recording itself goes on
  }
  return ML2REC_OK;
}

bool Camera2Source::startTap() {
  tapDeviceCallbacks_.context = this;
  tapDeviceCallbacks_.onDisconnected = [](void*, ACameraDevice*) {
    LOGW("tap camera disconnected: no more twin frames");
  };
  tapDeviceCallbacks_.onError = [](void*, ACameraDevice*, int error) {
    LOGW("tap camera error %d", error);
  };
  ANativeWindow* window = nullptr;
  const int32_t fps = static_cast<int32_t>(std::lround(cfg_.fps));
  const int32_t range[2] = {fps, fps};
  AImageReader_ImageListener listener{this, &Camera2Source::onImage};
  return AImageReader_new(static_cast<int32_t>(cfg_.width), static_cast<int32_t>(cfg_.height),
                          AIMAGE_FORMAT_YUV_420_888, 4, &tap_) == AMEDIA_OK &&
         AImageReader_setImageListener(tap_, &listener) == AMEDIA_OK &&
         AImageReader_getWindow(tap_, &window) == AMEDIA_OK &&
         ACameraManager_openCamera(manager_, "0", &tapDeviceCallbacks_, &tapDevice_) ==
             ACAMERA_OK &&
         ACaptureSessionOutputContainer_create(&tapOutputs_) == ACAMERA_OK &&
         ACaptureSessionOutput_create(window, &tapOutput_) == ACAMERA_OK &&
         ACaptureSessionOutputContainer_add(tapOutputs_, tapOutput_) == ACAMERA_OK &&
         ACameraOutputTarget_create(window, &tapTarget_) == ACAMERA_OK &&
         ACameraDevice_createCaptureRequest(tapDevice_, TEMPLATE_RECORD, &tapRequest_) ==
             ACAMERA_OK &&
         ACaptureRequest_addTarget(tapRequest_, tapTarget_) == ACAMERA_OK &&
         ACaptureRequest_setEntry_i32(tapRequest_, ACAMERA_CONTROL_AE_TARGET_FPS_RANGE, 2,
                                      range) == ACAMERA_OK &&
         ACameraDevice_createCaptureSession(tapDevice_, tapOutputs_, &sessionCallbacks_,
                                            &tapSession_) == ACAMERA_OK &&
         ACameraCaptureSession_setRepeatingRequest(tapSession_, nullptr, 1, &tapRequest_,
                                                   nullptr) == ACAMERA_OK;
}

void Camera2Source::stopTap() {
  if (tapSession_ != nullptr) {
    ACameraCaptureSession_stopRepeating(tapSession_);
    ACameraCaptureSession_close(tapSession_);
    tapSession_ = nullptr;
  }
  if (tapDevice_ != nullptr) {
    ACameraDevice_close(tapDevice_);
    tapDevice_ = nullptr;
  }
  if (tapRequest_ != nullptr) {
    ACaptureRequest_free(tapRequest_);
    tapRequest_ = nullptr;
  }
  if (tapTarget_ != nullptr) {
    ACameraOutputTarget_free(tapTarget_);
    tapTarget_ = nullptr;
  }
  if (tapOutput_ != nullptr) {
    ACaptureSessionOutput_free(tapOutput_);
    tapOutput_ = nullptr;
  }
  if (tapOutputs_ != nullptr) {
    ACaptureSessionOutputContainer_free(tapOutputs_);
    tapOutputs_ = nullptr;
  }
  if (tap_ != nullptr) {
    AImageReader_delete(tap_);
    tap_ = nullptr;
  }
}

void Camera2Source::stop() {
  stopTap();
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
  static_cast<Camera2Source*>(ctx)->pipeline_.onCaptureLost();
}

void Camera2Source::handleResult(const ACameraMetadata* result) {
  ACameraMetadata_const_entry e{};
  int64_t sensorTs = 0;
  if (ACameraMetadata_getConstEntry(result, ACAMERA_SENSOR_TIMESTAMP, &e) == ACAMERA_OK &&
      e.count > 0) {
    sensorTs = e.data.i64[0];
  }
  if (sensorTs == 0) {
    pipeline_.onCaptureLost();
    return;
  }
  FrameMeta meta;
  meta.rawTimeNs = sensorTs;
  meta.arrivalTNs = monotonicNs();
  if (ACameraMetadata_getConstEntry(result, ACAMERA_SYNC_FRAME_NUMBER, &e) == ACAMERA_OK &&
      e.count > 0) {
    meta.frameNumber = static_cast<uint64_t>(e.data.i64[0]);
  }
  if (ACameraMetadata_getConstEntry(result, ACAMERA_SENSOR_EXPOSURE_TIME, &e) == ACAMERA_OK &&
      e.count > 0) {
    meta.exposureS = static_cast<double>(e.data.i64[0]) * 1e-9;
  }
  if (ACameraMetadata_getConstEntry(result, ACAMERA_SENSOR_SENSITIVITY, &e) == ACAMERA_OK &&
      e.count > 0) {
    meta.gain = static_cast<double>(e.data.i32[0]) / 100.0;  // ISO 100 = gain 1
  }
  // [StartOfFrameTransfer, CentreOfExposure, EndOfFrameTransfer, ExternalCameraSync] in MLTime.
  int64_t centreMlTime = 0;
  if (ACameraMetadata_getConstEntry(result, mr_ ? kTagMrMlTimeTimestamps : kTagCvMlTimeTimestamps,
                                    &e) == ACAMERA_OK &&
      e.count >= 2) {
    centreMlTime = e.data.i64[1];
  }
  if (centreMlTime > 0) {
    meta.captureTNs = MlPerception::get().mlTimeToMonotonicNs(centreMlTime);
    meta.captureTimeSource = layout::CaptureTimeSource::kCentreOfExposure;
    meta.captureMlTimeNs = centreMlTime;
    meta.poseValid =
        MlPerception::get().rgbCameraPose(centreMlTime, &meta.position, &meta.orientation);
  }
  if (meta.captureTNs == 0) {
    // No vendor time: the sensor timestamp, BOOTTIME-based when the source is REALTIME.
    meta.captureTimeSource = layout::CaptureTimeSource::kSensorTimestamp;
    meta.captureMlTimeNs = 0;
    meta.captureTNs = timestampSource_ == ACAMERA_SENSOR_INFO_TIMESTAMP_SOURCE_REALTIME
                          ? sensorTs - (boottimeNs() - monotonicNs())
                          : sensorTs;
  }
  if (ACameraMetadata_getConstEntry(result, mr_ ? kTagMrIntrinsics : kTagCvIntrinsics, &e) ==
          ACAMERA_OK &&
      e.count >= 12) {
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
  pipeline_.onCaptureResult(sensorTs / 1000, meta);
}

void Camera2Source::onImage(void* ctx, AImageReader* reader) {
  auto* self = static_cast<Camera2Source*>(ctx);
  AImage* image = nullptr;
  if (AImageReader_acquireNextImage(reader, &image) != AMEDIA_OK || image == nullptr) {
    return;
  }
  TwinWriter* twin = self->pipeline_.twin();
  const uint32_t everyN = self->pipeline_.twinEveryN();
  if (twin != nullptr && everyN > 0 && (self->tapCount_++ % everyN) == 0) {
    const uint8_t* planes[3] = {};
    uint32_t rowStride[3] = {}, pixelStride[3] = {};
    for (int p = 0; p < 3; ++p) {
      uint8_t* data = nullptr;
      int len = 0;
      int32_t rs = 0, ps = 0;
      AImage_getPlaneData(image, p, &data, &len);
      AImage_getPlaneRowStride(image, p, &rs);
      AImage_getPlanePixelStride(image, p, &ps);
      planes[p] = data;
      rowStride[p] = static_cast<uint32_t>(rs);
      pixelStride[p] = static_cast<uint32_t>(ps);
    }
    int64_t ts = 0;
    AImage_getTimestamp(image, &ts);
    twin->offer(planes, rowStride, pixelStride, ts);
  }
  AImage_delete(image);
}

}  // namespace ml2rec
