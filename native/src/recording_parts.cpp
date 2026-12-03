#include "recording_parts.h"

#include <unistd.h>

namespace ml2rec {

std::string partPath(const std::string& path, int index) {
  return index == 0 ? path : path + "_" + std::to_string(index);
}

std::vector<std::string> partPaths(const std::string& path) {
  std::vector<std::string> paths;
  for (int i = 0; access(partPath(path, i).c_str(), F_OK) == 0; ++i) {
    paths.push_back(partPath(path, i));
  }
  return paths;
}

}  // namespace ml2rec
