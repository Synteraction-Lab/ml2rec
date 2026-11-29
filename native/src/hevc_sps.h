// Sets the colour range in H.265 parameter sets.
#pragma once

#include <cstddef>
#include <cstdint>

namespace ml2rec {

enum class HevcRange {
  kNoSps,        // no sequence parameter set in the data
  kFull,         // every sequence parameter set now says full range
  kUnsupported,  // one could not be read, or has no range flag; it was left as it was
};

// Sets video_full_range_flag in every sequence parameter set of Annex-B data, in place. ML2's
// encoder always writes "limited", whatever range it is asked for.
HevcRange setHevcFullRange(uint8_t* data, size_t size);

}  // namespace ml2rec
