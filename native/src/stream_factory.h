// Every stream there is, by name, with what makes it.
#pragma once

#include <memory>
#include <vector>

#include "config.h"
#include "stream_base.h"

namespace ml2rec {

struct StreamFactory {
  const char* name;
  // Throws std::invalid_argument.
  std::unique_ptr<StreamBase> (*make)(ConfigPart& part);
};

// In the order their streams have in a file.
const std::vector<StreamFactory>& streamFactories();

}  // namespace ml2rec
