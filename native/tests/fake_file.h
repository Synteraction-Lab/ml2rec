// A recording's file whose writes a test can stall.
#pragma once

#include <memory>
#include <string>
#include <vector>

#include <vrs/WriteFileHandler.h>

namespace fake_file {

std::unique_ptr<vrs::WriteFileHandler> create();
// Writes block from now on.
void stall();
// Waits until a write is blocked.
void waitUntilStalled();
void resume();

// The paths that were synced to the disk since the last call.
std::vector<std::string> takeSynced();

}  // namespace fake_file
