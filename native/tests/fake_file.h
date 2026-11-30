// The file of every recording in the test build: a real one whose writes a test can stall.
#pragma once

namespace fake_file {

// Writes block from now on.
void stall();
// Waits until a write is blocked.
void waitUntilStalled();
void resume();

}  // namespace fake_file
