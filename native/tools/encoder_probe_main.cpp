// Runs the encoder and Camera2 probes from an adb shell, for fast iteration without the app:
//   adb push ml2rec_encoder_probe libml2rec.so /data/local/tmp/
//   adb shell 'cd /data/local/tmp && LD_LIBRARY_PATH=. ./ml2rec_encoder_probe out'
// Camera2 needs the camera permission, which the shell may not have; the app runs both probes too.
#include <dlfcn.h>

#include <cstdio>
#include <string>

#include "ml2rec/ml2rec.h"

int main(int argc, char** argv) {
  const std::string out = argc > 1 ? argv[1] : "ml2rec_probe";
  // MediaCodec talks to the media service over binder; a plain executable must start the pool.
  if (void* binder = dlopen("libbinder_ndk.so", RTLD_NOW)) {
    if (auto start = reinterpret_cast<void (*)()>(dlsym(binder, "ABinderProcess_startThreadPool"))) {
      start();
    }
  }
  const int enc = ml2rec_probe_encoders(out.c_str());
  std::printf("encoder probe: %d %s\n", enc, enc ? ml2rec_last_error() : "");
  const int cam = ml2rec_probe_camera2((out + "/camera2.json").c_str());
  std::printf("camera2 probe: %d\n", cam);
  return enc == 0 ? 0 : 1;
}
