#pragma once

#include <string>

namespace ml2rec {

// Returns once what was written to the file so far is on the disk. False if the file cannot be opened or
// synced. Also takes a folder: its list of files.
bool syncToDisk(const std::string& path);

}  // namespace ml2rec
