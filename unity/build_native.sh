#!/bin/sh
# Builds libml2rec.so for ML2 and copies it, stripped, into the Unity package. ANDROID_NDK and
# ML2REC_MLSDK_DIR point at an NDK and a Magic Leap C SDK in other places.
set -e
cd "$(dirname "$0")/.."
NDK="${ANDROID_NDK:-/Applications/Unity/Hub/Editor/6000.0.37f1/PlaybackEngines/AndroidPlayer/NDK}"
cmake -G Ninja -S native -B native/build/android \
  -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=x86_64 -DANDROID_PLATFORM=29 -DANDROID_STL=c++_static -DCMAKE_BUILD_TYPE=Release \
  ${ML2REC_MLSDK_DIR:+-DML2REC_MLSDK_DIR="$ML2REC_MLSDK_DIR"}
ninja -C native/build/android
OUT=unity/Packages/io.github.frostyalien.ml2rec/Runtime/Plugins/Android/x86_64
"$NDK/toolchains/llvm/prebuilt/darwin-x86_64/bin/llvm-strip" -o "$OUT/libml2rec.so" native/build/android/libml2rec.so
ls -la "$OUT/libml2rec.so"
