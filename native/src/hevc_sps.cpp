#include "hevc_sps.h"

#include <array>

namespace ml2rec {
namespace {

constexpr int kNalSps = 33;
constexpr size_t kMaxSpsBytes = 512;
constexpr uint32_t kMaxShortTermRefPicSets = 64;
constexpr uint32_t kMaxDeltaPocs = 16;

// Reads the bits of one NAL unit, skipping emulation prevention bytes, and remembers where each
// byte came from. Reading past the end sets `ok` to false and returns zeros.
class SpsBits {
 public:
  SpsBits(uint8_t* nal, size_t size) : nal_(nal) {
    int zeros = 0;
    for (size_t i = 0; i < size && count_ < kMaxSpsBytes; ++i) {
      if (zeros >= 2 && nal[i] == 3) {
        zeros = 0;
        continue;
      }
      zeros = nal[i] == 0 ? zeros + 1 : 0;
      source_[count_++] = i;
    }
  }

  bool ok() const { return ok_; }
  void fail() { ok_ = false; }

  uint32_t u(int bits) {
    uint32_t v = 0;
    for (int i = 0; i < bits; ++i) {
      v = (v << 1) | bit();
    }
    return v;
  }
  bool flag() { return bit() != 0; }
  void skip(int bits) {
    for (int i = 0; i < bits; ++i) bit();
  }
  uint32_t ue() {
    int zeros = 0;
    while (ok_ && bit() == 0) {
      if (++zeros > 31) {
        ok_ = false;
        return 0;
      }
    }
    return ok_ ? (1u << zeros) - 1 + u(zeros) : 0;
  }

  // Sets the bit most recently read.
  void setLastBit() {
    const size_t at = pos_ - 1;
    nal_[source_[at / 8]] |= static_cast<uint8_t>(0x80 >> (at % 8));
  }

 private:
  uint32_t bit() {
    if (!ok_ || pos_ / 8 >= count_) {
      ok_ = false;
      return 0;
    }
    const uint8_t byte = nal_[source_[pos_ / 8]];
    const uint32_t v = (byte >> (7 - pos_ % 8)) & 1;
    ++pos_;
    return v;
  }

  uint8_t* nal_;
  std::array<size_t, kMaxSpsBytes> source_{};
  size_t count_ = 0;
  size_t pos_ = 0;
  bool ok_ = true;
};

void skipProfileTierLevel(SpsBits& b, uint32_t maxSubLayersMinus1) {
  b.skip(88 + 8);
  bool profile[8] = {}, level[8] = {};
  for (uint32_t i = 0; i < maxSubLayersMinus1; ++i) {
    profile[i] = b.flag();
    level[i] = b.flag();
  }
  if (maxSubLayersMinus1 > 0) {
    b.skip(2 * (8 - static_cast<int>(maxSubLayersMinus1)));
  }
  for (uint32_t i = 0; i < maxSubLayersMinus1; ++i) {
    if (profile[i]) b.skip(88);
    if (level[i]) b.skip(8);
  }
}

void skipShortTermRefPicSets(SpsBits& b) {
  const uint32_t sets = b.ue();
  if (sets > kMaxShortTermRefPicSets) {
    b.fail();
  }
  for (uint32_t s = 0; s < sets && b.ok(); ++s) {
    if (s > 0 && b.flag()) {  // predicted from another set
      b.fail();
      return;
    }
    const uint32_t negative = b.ue(), positive = b.ue();
    if (negative > kMaxDeltaPocs || positive > kMaxDeltaPocs) {
      b.fail();
      return;
    }
    for (uint32_t j = 0; j < negative + positive && b.ok(); ++j) {
      b.ue();
      b.skip(1);
    }
  }
}

// H.265 7.3.2.2, up to video_full_range_flag in the VUI. Scaling lists and predicted reference
// picture sets are not read: no encoder here writes them.
bool setFullRange(uint8_t* nal, size_t size) {
  SpsBits b(nal, size);
  b.skip(16);  // NAL header
  b.skip(4);
  const uint32_t maxSubLayersMinus1 = b.u(3);
  b.skip(1);
  skipProfileTierLevel(b, maxSubLayersMinus1);
  b.ue();               // seq_parameter_set_id
  if (b.ue() == 3) {    // chroma_format_idc
    b.skip(1);
  }
  b.ue();               // width
  b.ue();               // height
  if (b.flag()) {       // conformance window
    for (int i = 0; i < 4; ++i) b.ue();
  }
  b.ue();               // bit depths
  b.ue();
  const uint32_t log2MaxPocLsb = b.ue() + 4;
  const bool perSubLayer = b.flag();
  for (uint32_t i = perSubLayer ? 0 : maxSubLayersMinus1; i <= maxSubLayersMinus1; ++i) {
    for (int k = 0; k < 3; ++k) b.ue();
  }
  for (int i = 0; i < 6; ++i) b.ue();  // coding block and transform sizes
  if (b.flag() && b.flag()) {          // scaling lists enabled, and present here
    return false;
  }
  b.skip(2);            // asymmetric motion partitions, sample adaptive offset
  if (b.flag()) {       // pcm
    b.skip(8);
    b.ue();
    b.ue();
    b.skip(1);
  }
  skipShortTermRefPicSets(b);
  if (b.flag()) {       // long-term reference pictures
    const uint32_t n = b.ue();
    if (n > 32 || log2MaxPocLsb > 16) b.fail();
    for (uint32_t i = 0; i < n && b.ok(); ++i) b.skip(static_cast<int>(log2MaxPocLsb) + 1);
  }
  b.skip(2);            // temporal motion vectors, strong intra smoothing
  if (!b.flag()) {      // VUI
    return false;
  }
  if (b.flag() && b.u(8) == 255) {  // aspect ratio
    b.skip(32);
  }
  if (b.flag()) {       // overscan
    b.skip(1);
  }
  if (!b.flag()) {      // video signal type
    return false;
  }
  b.skip(3);            // video_format
  b.skip(1);            // video_full_range_flag
  if (!b.ok()) {
    return false;
  }
  b.setLastBit();
  return true;
}

}  // namespace

HevcRange setHevcFullRange(uint8_t* data, size_t size) {
  HevcRange result = HevcRange::kNoSps;
  size_t i = 0;
  while (i + 3 < size) {
    if (data[i] != 0 || data[i + 1] != 0 || data[i + 2] != 1) {
      ++i;
      continue;
    }
    const size_t start = i + 3;
    const int type = (data[start] >> 1) & 0x3f;
    if (type < 32) {
      break;  // picture data: the parameter sets come before it
    }
    size_t end = start;
    while (end < size && !(end + 2 < size && data[end] == 0 && data[end + 1] == 0 && data[end + 2] <= 1)) {
      ++end;
    }
    if (type == kNalSps) {
      const bool set = setFullRange(data + start, end - start);
      if (!set) {
        result = HevcRange::kUnsupported;
      } else if (result == HevcRange::kNoSps) {
        result = HevcRange::kFull;
      }
    }
    i = end;
  }
  return result;
}

}  // namespace ml2rec
