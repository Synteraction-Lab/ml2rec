// A recording's file whose writes a test can stall or fail.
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
// Writes fail from now on, as on a full disk.
void fail();
// Writes go through again.
void resume();

// Syncs fail from now on, or work again.
void failSyncs(bool fail);
// The next sync throws.
void throwOnNextSync();
// The paths that were synced to the disk since the last call, or tried.
std::vector<std::string> takeSynced();

}  // namespace fake_file
