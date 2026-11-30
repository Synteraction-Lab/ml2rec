#pragma once

#include <memory>

#include <vrs/WriteFileHandler.h>

namespace ml2rec {

// The file a recording is written through; null for VRS's own. Tests replace it.
std::unique_ptr<vrs::WriteFileHandler> createFileHandler();

}  // namespace ml2rec
