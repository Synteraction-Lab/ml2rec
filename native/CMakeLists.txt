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

option(ML2REC_BUILD_TESTS "Build host tests" ON)
if(ANDROID)
  set(ML2REC_BUILD_TESTS OFF)
endif()

list(APPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/cmake)
include(Dependencies)
include(VrsCore)
