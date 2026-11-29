// Device probes: what the hardware encoders and the cameras actually do on this device.
#pragma once

#include <string>

namespace ml2rec {

int probeEncoders(const std::string& outDir);
int probeCamera2(const std::string& outJsonPath);

}  // namespace ml2rec
