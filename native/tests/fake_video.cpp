#include "fake_video.h"

#include "fake_openxr.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <deque>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>

#include "clock.h"
#include "stop_event.h"
#include "video_platform.h"

namespace fake_video {
namespace {

std::mutex gMutex;
std::optional<Options> gOptions;  // set while the fakes are installed
std::vector<std::string> gEvents;
std::atomic<int> gViolations{0};
std::atomic<int> gEncodersWithInput{0};
std::atomic<int> gDequeues{0};
std::atomic<int> gHeldOutputs{0};
std::atomic<int> gPoseLookups{0};

Options options() {
  std::lock_guard<std::mutex> lock(gMutex);
  return gOptions.value_or(Options{});
}

// A lookup in Magic Leap's world. The head's is the one the options slow down.
void lookUp(bool head) {
  if (fake_xr::gForbiddenThread.load() == std::this_thread::get_id()) ++fake_xr::gForbiddenCalls;
  if (!head) return;
  ++gPoseLookups;
  const Options opt = options();
  if (opt.poseLookupThrows) throw std::runtime_error("pose lookup");
  if (opt.poseLookupNs > 0) std::this_thread::sleep_for(std::chrono::nanoseconds(opt.poseLookupNs));
}

std::string label(ml2rec::VideoKind kind) { return kind == ml2rec::VideoKind::kRgbMr ? "rgb_mr" : "rgb_cv"; }

void event(ml2rec::VideoKind kind, const char* what) {
  std::lock_guard<std::mutex> lock(gMutex);
  gEvents.push_back(label(kind) + " " + what);
}

// On a thread of its own: the caller may be blocked in joins afterwards, and a ManualClock waits for
// every thread that has ever waited on it.
void waitOnOwnThread(int64_t ns) {
  if (ns > 0) {
    std::thread([ns] { ml2rec::StopEvent().waitForNs(ns); }).join();
  }
}

// What the camera draws into. It outlives both sides, so a late frame is a violation, not a crash.
struct Surface {
  std::mutex mutex;
  bool open = true;
  std::deque<int64_t> ptsUs;
  bool ended = false;
  bool syncRequested = false;
  ml2rec::StopEvent outputChanged;  // set when there is something to take out
};

class FakeEncoder : public ml2rec::Encoder {
 public:
  ~FakeEncoder() override {
    {
      std::lock_guard<std::mutex> lock(surface_->mutex);
      surface_->open = false;
    }
    event(kind_, "encoder freed");
  }

  int start(const ml2rec::VideoConfig& config, bool) override {
    if (fake_video::options().encoderThrows) throw std::runtime_error("no encoder");
    kind_ = config.kind;
    ++gEncodersWithInput;
    gop_ = config.keyframeIntervalFrames > 0 ? static_cast<int>(config.keyframeIntervalFrames) : 30;
    return ML2REC_OK;
  }
  std::string name() const override { return "fake.hevc.encoder"; }
  void* inputSurface() const override { return const_cast<std::shared_ptr<Surface>*>(&surface_); }
  void requestSync() override {
    if (gaveOutput_ && options().syncRequestThrows) throw std::runtime_error("sync request");
    std::lock_guard<std::mutex> lock(surface_->mutex);
    surface_->syncRequested = true;
  }
  ptrdiff_t fillInput(const ml2rec_image_frame&) override { return 0; }
  void queueInput(ptrdiff_t, int64_t ptsUs) override {
    std::lock_guard<std::mutex> lock(surface_->mutex);
    if (surface_->ended) ++gViolations;
    surface_->ptsUs.push_back(ptsUs);
    surface_->outputChanged.set();
  }
  void endInput() override {
    event(kind_, "encoder input ended");
    --gEncodersWithInput;
    std::lock_guard<std::mutex> lock(surface_->mutex);
    surface_->ended = true;
    if (!options().encoderNeverEnds) surface_->outputChanged.set();
  }

  ml2rec::EncoderOutput dequeue(int64_t timeoutUs) override {
    ++gDequeues;
    if (timeoutUs < 0) ++gViolations;  // Android waits for ever
    const Options opt = options();
    if (opt.dequeueThrows) throw std::runtime_error("dequeue");
    for (int attempt = 0; attempt < 2; ++attempt) {
      ml2rec::EncoderOutput out;
      {
        std::lock_guard<std::mutex> lock(surface_->mutex);
        surface_->outputChanged.reset();
        if (!surface_->ptsUs.empty()) {
          if (opt.encoderFails) {
            out.kind = ml2rec::EncoderOutput::Kind::kFailed;
            return out;
          }
          out.kind = ml2rec::EncoderOutput::Kind::kFrame;
          out.ptsUs = surface_->ptsUs.front();
          surface_->ptsUs.pop_front();
          out.keyframe = sinceKey_ >= gop_ || surface_->syncRequested;
          if (out.keyframe) {
            sinceKey_ = 0;
            surface_->syncRequested = false;
          }
          ++sinceKey_;
        } else if (surface_->ended && !opt.encoderNeverEnds &&
                   !(opt.encodersEndTogether && gEncodersWithInput > 0)) {
          out.kind = ml2rec::EncoderOutput::Kind::kFrame;
          out.end = true;
          ++gHeldOutputs;
          return out;
        }
      }
      if (out.kind == ml2rec::EncoderOutput::Kind::kFrame) {
        if (opt.encoderLatencyNs > 0) {
          std::this_thread::sleep_for(std::chrono::nanoseconds(opt.encoderLatencyNs));
        }
        data_.assign(opt.frameBytes, 0xab);
        const uint8_t nal[] = {0, 0, 0, 1, static_cast<uint8_t>((out.keyframe ? 32 : 1) << 1), 1};
        std::memcpy(data_.data(), nal, sizeof(nal));
        out.data = data_.data();
        out.size = data_.size();
        ++gHeldOutputs;
        gaveOutput_ = true;
        return out;
      }
      if (attempt == 0) {
        surface_->outputChanged.waitForNs(timeoutUs * 1000);
      }
    }
    return {};
  }
  void release(const ml2rec::EncoderOutput&) override {
    if (--gHeldOutputs < 0) ++gViolations;
  }

 private:
  ml2rec::VideoKind kind_ = ml2rec::VideoKind::kRgbCv;
  int gop_ = 30;
  int sinceKey_ = 1 << 20;  // the first frame is a keyframe
  std::atomic<bool> gaveOutput_{false};
  std::shared_ptr<Surface> surface_ = std::make_shared<Surface>();
  std::vector<uint8_t> data_;
};

class FakeCamera : public ml2rec::Camera {
 public:
  FakeCamera(ml2rec::CameraListener& listener, const ml2rec::VideoConfig& config)
      : listener_(listener), config_(config), options_(options()) {}
  ~FakeCamera() override {
    if (thread_.joinable()) {
      ++gViolations;  // freed while it runs
      stop();
    }
  }

  int start(void* surface) override {
    event(config_.kind, "camera opening");
    surface_ = *static_cast<std::shared_ptr<Surface>*>(surface);
    waitOnOwnThread(options_.cameraOpenNs);
    if (options_.cameraThrows) throw std::runtime_error("camera");
    if (options_.cameraOpenFails) {
      return ML2REC_ERR_DEVICE;
    }
    event(config_.kind, "camera opened");
    thread_ = std::thread([this] { run(); });
    return ML2REC_OK;
  }

  void stop() override {
    event(config_.kind, "camera closing");
    stop_.set();
    if (thread_.joinable()) {
      thread_.join();
    }
    waitOnOwnThread(options_.cameraCloseNs);
    event(config_.kind, "camera closed");
  }

 private:
  void run() {
    std::optional<fake_xr::ForbidCalls> forbid;
    if (options_.cameraForbidsRuntimeCalls) forbid.emplace();
    const int64_t startNs = ml2rec::monotonicNs();
    const int64_t periodNs = static_cast<int64_t>(1e9 / config_.fps);
    uint64_t n = 0;
    while (!stop_.waitForNs(periodNs)) {
      const int64_t now = ml2rec::monotonicNs();
      if (options_.cameraFailsAfterNs > 0 && now - startNs >= options_.cameraFailsAfterNs) {
        listener_.onCameraFailed();
        return;
      }
      // The result first: a frame that comes before it makes the encoder's thread wait in real time.
      if (options_.resultsStopAfterNs == 0 || now - startNs < options_.resultsStopAfterNs) {
        ml2rec::FrameMeta meta;
        meta.captureTNs = now - 20000000;
        meta.captureMlTimeNs = meta.captureTNs + kMlTimeOffsetNs;
        meta.rawTimeNs = now;
        meta.arrivalTNs = now;
        meta.frameNumber = n++;
        listener_.onCaptureResult(now / 1000, meta);
      }
      std::lock_guard<std::mutex> lock(surface_->mutex);
      if (!surface_->open || surface_->ended) {
        ++gViolations;  // a frame into an encoder whose input has ended
      } else {
        surface_->ptsUs.push_back(now / 1000);
        surface_->outputChanged.set();
      }
    }
  }

  ml2rec::CameraListener& listener_;
  const ml2rec::VideoConfig config_;
  const Options options_;
  std::shared_ptr<Surface> surface_;
  ml2rec::StopEvent stop_;
  std::thread thread_;
};

}  // namespace

Install::Install(const Options& options) {
  std::lock_guard<std::mutex> lock(gMutex);
  gOptions = options;
  gEvents.clear();
  gViolations = 0;
  gEncodersWithInput = 0;
  gDequeues = 0;
  gHeldOutputs = 0;
  gPoseLookups = 0;
}

Install::~Install() {
  std::lock_guard<std::mutex> lock(gMutex);
  gOptions.reset();
}

std::vector<std::string> events() {
  std::lock_guard<std::mutex> lock(gMutex);
  return gEvents;
}

int violations() { return gViolations; }
int dequeues() { return gDequeues; }
int heldOutputs() { return gHeldOutputs; }
int poseLookups() { return gPoseLookups; }

ml2rec::Pose cameraPose(int64_t mlTime) {
  const float t = static_cast<float>(mlTime % 1000000000000LL) * 1e-9f;
  const XrQuaternionf q = fake_xr::yaw(0.2f * t);
  return {{0.03f * t, 1.6f, -0.01f * t}, {q.x, q.y, q.z, q.w}};
}

bool installed() {
  std::lock_guard<std::mutex> lock(gMutex);
  return gOptions.has_value();
}

}  // namespace fake_video

namespace ml2rec {

std::unique_ptr<Encoder> createEncoder() {
  return fake_video::installed() ? std::make_unique<fake_video::FakeEncoder>() : nullptr;
}
std::unique_ptr<Camera> createCamera(CameraListener& listener, const ml2rec::VideoConfig& config) {
  return std::make_unique<fake_video::FakeCamera>(listener, config);
}
void prepareMlPerception() {}
bool rgbCameraPose(int64_t mlTime, Vec3f* position, Quatf* orientation) {
  fake_video::lookUp(false);
  const Pose p = fake_video::cameraPose(mlTime);
  *position = p.position;
  *orientation = p.orientation;
  return true;
}
Pose mlHeadPose(int64_t mlTime) {
  fake_video::lookUp(true);
  // As the fake runtime turns the head.
  const XrTime t = mlTime - fake_video::kMlTimeOffsetNs + fake_xr::gXrOffsetNs;
  const XrQuaternionf q = fake_xr::yaw(fake_xr::headYaw(t) + fake_video::kMlworldYaw);
  return {{fake_video::kMlworldShiftM, 1.6f, 0}, {q.x, q.y, q.z, q.w}};
}

}  // namespace ml2rec
