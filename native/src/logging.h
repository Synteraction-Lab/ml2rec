#pragma once

#if defined(__ANDROID__)
#include <android/log.h>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "ml2rec", __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, "ml2rec", __VA_ARGS__)
#else
#include <cstdio>

#define LOGI(...) (std::printf("ml2rec: " __VA_ARGS__), std::printf("\n"))
#define LOGW(...) LOGI(__VA_ARGS__)
#endif
