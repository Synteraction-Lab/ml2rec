// The files of one recording: VRS splits a large one into parts.
#pragma once

#include <string>
#include <vector>

namespace ml2rec {

// The path of one part of a recording: VRS splits it into path, path_1, path_2 and so on.
std::string partPath(const std::string& path, int index);
// The paths of the parts there are.
std::vector<std::string> partPaths(const std::string& path);

}  // namespace ml2rec
