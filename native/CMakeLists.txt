cmake_minimum_required(VERSION 3.22)
project(ml2rec VERSION 0.0.1 LANGUAGES C CXX)

# Two targets: Android x86-64 (the product) and the host, for quick tests only.
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

if(ANDROID AND NOT CMAKE_AR MATCHES "llvm-ar")
  # CMake's Android support can pick the host's ar, which writes empty archives from ELF objects.
  get_filename_component(ML2REC_NDK_BIN "${CMAKE_RANLIB}" DIRECTORY)
  set(CMAKE_AR "${ML2REC_NDK_BIN}/llvm-ar" CACHE FILEPATH "Archiver" FORCE)
  set(CMAKE_AR "${ML2REC_NDK_BIN}/llvm-ar")
endif()

option(ML2REC_BUILD_TESTS "Build host tests" ON)
if(ANDROID)
  set(ML2REC_BUILD_TESTS OFF)
endif()

set(ML2REC_SANITIZE "" CACHE STRING "Sanitizer for a host build, for example thread or address")
if(ML2REC_SANITIZE)
  # VRS too: its writer thread takes part in every race there could be.
  add_compile_options(-fsanitize=${ML2REC_SANITIZE} -fno-omit-frame-pointer -g)
  add_link_options(-fsanitize=${ML2REC_SANITIZE})
endif()

list(APPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/cmake)
include(Dependencies)
include(VrsCore)

set(ML2REC_SOURCES
  src/capi.cpp
  src/clock.cpp
  src/session.cpp
  src/streams.cpp
  src/frame_matcher.cpp
  src/hevc_sps.cpp
  src/video_stream.cpp
  src/xr_reader.cpp
)
if(ANDROID)
  list(APPEND ML2REC_SOURCES
    src/android/video_pipeline.cpp
    src/android/camera2_source.cpp
    src/android/ml_perception.cpp
  )
endif()

add_library(ml2rec SHARED ${ML2REC_SOURCES})
target_include_directories(ml2rec
  PUBLIC include
  PRIVATE src)
target_compile_definitions(ml2rec PRIVATE ML2REC_BUILDING XR_USE_TIMESPEC)
target_compile_options(ml2rec PRIVATE -Wall -Wextra -Wno-unused-parameter -fvisibility=hidden)
target_link_libraries(ml2rec PRIVATE vrs_core ml2rec_openxr_headers)
if(ANDROID)
  target_compile_definitions(ml2rec PRIVATE ML2REC_ANDROID_PIPELINE)
  target_link_libraries(ml2rec PRIVATE mediandk camera2ndk nativewindow android log dl)
  # Export only the C ABI.
  target_link_options(ml2rec PRIVATE
    "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/ml2rec.map"
    -Wl,--gc-sections -Wl,--exclude-libs,ALL -Wl,-z,max-page-size=16384)
  set_target_properties(ml2rec PROPERTIES LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/ml2rec.map)
endif()

if(ML2REC_BUILD_TESTS)
  enable_testing()
  include(GoogleTest)
  add_executable(ml2rec_tests
    tests/frame_matcher_test.cpp
    tests/hevc_sps_test.cpp
    src/frame_matcher.cpp
    src/hevc_sps.cpp
    tests/video_stream_test.cpp
    src/video_stream.cpp
    src/clock.cpp
    tests/streams_test.cpp
    src/streams.cpp
    tests/session_test.cpp
    tests/abi_test.cpp)
  target_include_directories(ml2rec_tests PRIVATE src)
  target_link_libraries(ml2rec_tests PRIVATE ml2rec vrs_core ml2rec_openxr_headers GTest::gtest_main)
  gtest_discover_tests(ml2rec_tests DISCOVERY_TIMEOUT 30)

  add_executable(ml2rec_write_synthetic tools/write_synthetic_main.cpp)
  target_link_libraries(ml2rec_write_synthetic PRIVATE ml2rec ml2rec_openxr_headers)
endif()
