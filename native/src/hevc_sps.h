// Repairs the sequence parameter sets (SPS) of ML2's H.265 encoder.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ml2rec {

enum class HevcFix {
  kNoSps,        // no sequence parameter set in the data
  kFixed,        // every sequence parameter set is right now
  kUnsupported,  // one could not be read or lacks the fields; it was kept as it was
};

// Copies Annex-B data into `out`, with every sequence parameter set corrected:
//  - the picture is `width` x `height`. The encoder pads its frames (1440 columns to 1472) without
//    a conformance window, so players show the padding;
//  - the colours are full range BT.601, as the camera's are. The encoder says limited range and
//    leaves the standard unspecified, whatever it is asked for.
// `out` is filled only when it returns kFixed; otherwise it is left empty (nothing is reserved
// or copied when no SPS is rewritten), and the caller keeps `data` as it is.
HevcFix fixHevcSps(const uint8_t* data, size_t size, uint32_t width, uint32_t height,
                   std::vector<uint8_t>& out);

}  // namespace ml2rec
