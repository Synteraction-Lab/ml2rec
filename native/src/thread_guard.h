// Keeps an exception on a core thread, or in a callback from the system, from ending the app.
#pragma once

#include <exception>

#include "logging.h"

namespace ml2rec {

// Runs `body`. If it throws, logs that and calls `failed`, which must not throw.
template <typename Body, typename Failed>
void guardThread(const char* what, Body&& body, Failed&& failed) noexcept {
  try {
    body();
  } catch (const std::exception& e) {
    LOGW("%s: %s", what, e.what());
    failed();
  } catch (...) {
    LOGW("%s: unknown exception", what);
    failed();
  }
}

}  // namespace ml2rec
