#pragma once

#include <android/log.h>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "ml2rec", __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, "ml2rec", __VA_ARGS__)
