// Annex-B H.265 parameter sets for the tests of fixHevcSps and the video pipeline.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace hevc_samples {

// Parameter sets only, no picture data. ML2's encoder at 1440x1080, and libx265 at 640x480.
constexpr const char* kMl2Vps = "40010c01ffff216000000300b000000300000300992c09";
constexpr const char* kMl2Sps =
    "420101216000000300b00000030000030099a002e0801107cbb2e4908444b9948101010040";
constexpr const char* kMl2SpsFixed =
    "420101216000000300b00000030000030099a002e080110708cbb2e4908444b9958283028040";
constexpr const char* kMl2Pps = "4401e0f7c0cc90";
constexpr const char* kX265Sps =
    "42010101600000030090000003000003005aa0050201e165959a4932b9a830303020000003002000000303c1";
// kX265Sps-like, with video_signal_type_present_flag and vui_parameters_present_flag cleared.
constexpr const char* kX265SpsNoSignalType =
    "42010101600000030090000003000003005aa0050201e165959a4932bc04a004";
constexpr const char* kX265SpsNoVui =
    "42010101600000030090000003000003005aa0050201e165959a4932b405a004";

inline std::vector<uint8_t> annexB(const std::vector<const char*>& nals) {
  std::vector<uint8_t> out;
  for (const char* hex : nals) {
    out.insert(out.end(), {0, 0, 0, 1});
    for (const char* p = hex; *p != 0; p += 2) {
      out.push_back(static_cast<uint8_t>(std::stoi(std::string(p, 2), nullptr, 16)));
    }
  }
  return out;
}

}  // namespace hevc_samples
