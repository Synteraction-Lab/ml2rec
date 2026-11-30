# Native (C++) instructions

This directory builds `libml2rec.so` for Android x86-64 (API 29). It contains:
- the VRS writer: vrslib, cross-compiled;
- per-stream bounded queues and writer threads;
- encoders: the AMD hardware H.265 encoder via NDK `AMediaCodec`, libopus, libjpeg-turbo, zstd;
- native capture for high-bandwidth streams;
- the `extern "C"` shim that C# calls.

## Rules
- C++17, which is what VRS requires. Use `<cstdint>` types only.
- The C ABI is small and stable. C++ exceptions never cross it: every exported function catches everything and returns a status code.
- Sensor callback threads never allocate, lock a contended mutex, or block. They copy at most once into a preallocated slot and hand off.
- Each stream owns a bounded queue. When it is full, drop the frame and increment that stream's drop counter.
- `AMediaCodec`:
  - Match outputs to capture metadata by presentation time, never by order. It is the capture `t_ns`/1000 for frames the core queues; for a surface the camera sets it, to the sensor timestamp.
  - Set `max-bframes` = 0.
  - Request a sync frame at start, after resume, and after any reconfiguration.
  - Confirm with `AMediaCodec_getName` that the codec is hardware, and log the name.
  - Count sessions against the budget in `docs/design.md`.
- VRS records are stamped with capture time. The background writer's flush cutoff trails by about 2 s, so late frames stay in order.
- Tiling several cameras into one encoded image is allowed only when their capture times agree within the configured tolerance.

## Build
- Host (quick tests only; never shipped):
  `cmake -G Ninja -S native -B native/build/host && ninja -C native/build/host && ctest --test-dir native/build/host --output-on-failure`
- Host under ThreadSanitizer, with the debug checks (`NDEBUG` off). It covers no Android code (cameras, encoder):
  `cmake -G Ninja -S native -B native/build/tsan -DCMAKE_BUILD_TYPE=Debug -DML2REC_SANITIZE=thread && ninja -C native/build/tsan && ctest --test-dir native/build/tsan --output-on-failure`
- Android x86-64, with the NDK that Unity bundles (or r27c):
  `cmake -G Ninja -S native -B native/build/android -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake -DANDROID_ABI=x86_64 -DANDROID_PLATFORM=29 -DANDROID_STL=c++_static`
- The Magic Leap C SDK must be installed: its `XR_ML_eye_tracker.h` is not in the Khronos headers yet. Set `ML2REC_MLSDK_DIR` if it is not at `~/MagicLeap/mlsdk/v1.12.0`.
- Dependencies are fetched at pinned versions with SHA-256 hashes into `native/.deps-cache/`. A version bump is one `build` commit that changes the URL and the hash.

## Style
- Format with clang-format (`native/.clang-format`).
- Names say their units (`t_ns`, `exposure_s`).
- Follow the root comment policy. Every codec or SDK workaround gets a one-line *why*.
