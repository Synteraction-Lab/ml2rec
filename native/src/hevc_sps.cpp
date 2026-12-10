#include "hevc_sps.h"


namespace ml2rec {
namespace {

constexpr int kNalSps = 33;
constexpr size_t kMaxSpsBytes = 512;
constexpr uint32_t kMaxShortTermRefPicSets = 64;
constexpr uint32_t kMaxDeltaPocs = 16;
// H.265 colour description: BT.601 with 625 lines, SDR video, as the camera's frames are.
constexpr uint32_t kPrimariesBt601_625 = 5;
constexpr uint32_t kTransferSmpte170m = 6;
constexpr uint32_t kMatrixBt601_625 = 5;

// The bits of one NAL unit without its emulation prevention bytes. Reading past the end sets `ok`
// to false and returns zeros.
class SpsBits {
 public:
  SpsBits(const uint8_t* nal, size_t size) {
    int zeros = 0;
    for (size_t i = 0; i < size && bits_.size() < kMaxSpsBytes * 8; ++i) {
      if (zeros >= 2 && nal[i] == 3) {
        zeros = 0;
        continue;
      }
      zeros = nal[i] == 0 ? zeros + 1 : 0;
      for (int b = 7; b >= 0; --b) bits_.push_back((nal[i] >> b) & 1);
    }
  }

  bool ok() const { return ok_; }
  void fail() { ok_ = false; }
  size_t position() const { return pos_; }
  std::vector<uint8_t>& bits() { return bits_; }

  uint32_t u(int n) {
    uint32_t v = 0;
    for (int i = 0; i < n; ++i) v = (v << 1) | bit();
    return v;
  }
  bool flag() { return bit() != 0; }
  void skip(int n) {
    for (int i = 0; i < n; ++i) bit();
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

 private:
  uint32_t bit() {
    if (!ok_ || pos_ >= bits_.size()) {
      ok_ = false;
      return 0;
    }
    return bits_[pos_++];
  }

  std::vector<uint8_t> bits_;  // one bit per element
  size_t pos_ = 0;
  bool ok_ = true;
};

void appendUe(std::vector<uint8_t>& out, uint32_t v) {
  const uint64_t code = static_cast<uint64_t>(v) + 1;
  int length = 0;
  while ((code >> length) > 1) ++length;
  for (int i = 0; i < length; ++i) out.push_back(0);
  for (int i = length; i >= 0; --i) out.push_back((code >> i) & 1);
}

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

// A change of `length` bits at `start` into `bits`.
struct Edit {
  size_t start;
  size_t length;
  std::vector<uint8_t> bits;
};

// H.265 7.3.2.2, up to the colour description in the VUI. Scaling lists and predicted reference
// picture sets are not read: no encoder here writes them. Returns false when the parameter set
// cannot be fixed.
bool fixSps(const uint8_t* nal, size_t size, uint32_t width, uint32_t height,
            std::vector<uint8_t>& out) {
  SpsBits b(nal, size);
  b.skip(16);  // NAL header
  b.skip(4);
  const uint32_t maxSubLayersMinus1 = b.u(3);
  b.skip(1);
  skipProfileTierLevel(b, maxSubLayersMinus1);
  b.ue();                               // seq_parameter_set_id
  const uint32_t chroma = b.ue();       // chroma_format_idc
  if (chroma == 3) {
    b.skip(1);
  }
  const uint32_t subWidth = chroma == 1 || chroma == 2 ? 2 : 1;
  const uint32_t subHeight = chroma == 1 ? 2 : 1;
  const uint32_t codedWidth = b.ue();
  const uint32_t codedHeight = b.ue();
  const size_t windowStart = b.position();
  const bool window = b.flag();
  uint32_t left = 0, right = 0, top = 0, bottom = 0;
  if (window) {
    left = b.ue();
    right = b.ue();
    top = b.ue();
    bottom = b.ue();
  }
  const size_t windowEnd = b.position();
  // The offsets of a broken parameter set can be huge: compare before multiplying.
  if (!b.ok() || width > codedWidth || height > codedHeight || left > codedWidth ||
      top > codedHeight || codedWidth > 16384 || codedHeight > 16384) {
    return false;
  }
  const uint32_t leftLuma = left * subWidth, topLuma = top * subHeight;
  if (width + leftLuma > codedWidth || height + topLuma > codedHeight) {
    return false;
  }
  const uint32_t rightLuma = codedWidth - width - leftLuma, bottomLuma = codedHeight - height - topLuma;
  if (rightLuma % subWidth != 0 || bottomLuma % subHeight != 0) {
    return false;
  }
  const uint32_t newRight = rightLuma / subWidth, newBottom = bottomLuma / subHeight;

  b.ue();  // bit depths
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
  b.skip(2);       // asymmetric motion partitions, sample adaptive offset
  if (b.flag()) {  // pcm
    b.skip(8);
    b.ue();
    b.ue();
    b.skip(1);
  }
  skipShortTermRefPicSets(b);
  if (b.flag()) {  // long-term reference pictures
    const uint32_t n = b.ue();
    if (n > 32 || log2MaxPocLsb > 16) b.fail();
    for (uint32_t i = 0; i < n && b.ok(); ++i) b.skip(static_cast<int>(log2MaxPocLsb) + 1);
  }
  b.skip(2);  // temporal motion vectors, strong intra smoothing
  if (!b.flag()) {  // VUI
    return false;
  }
  if (b.flag() && b.u(8) == 255) {  // aspect ratio
    b.skip(32);
  }
  if (b.flag()) {  // overscan
    b.skip(1);
  }
  if (!b.flag()) {  // video signal type
    return false;
  }
  b.skip(3);  // video_format
  const size_t rangeAt = b.position();
  b.skip(1);
  const bool description = b.flag();
  if (description) {
    b.skip(24);
  }
  if (!b.ok()) {
    return false;
  }

  std::vector<Edit> edits;
  Edit colour{rangeAt, description ? 26u : 2u, {1, 1}};  // range flag, description flag, values
  for (uint32_t v : {kPrimariesBt601_625, kTransferSmpte170m, kMatrixBt601_625}) {
    for (int i = 7; i >= 0; --i) colour.bits.push_back((v >> i) & 1);
  }
  edits.push_back(colour);
  Edit crop{windowStart, windowEnd - windowStart, {}};
  const bool cropped = left != 0 || newRight != 0 || top != 0 || newBottom != 0;
  crop.bits.push_back(cropped ? 1 : 0);
  if (cropped) {
    for (uint32_t v : {left, newRight, top, newBottom}) appendUe(crop.bits, v);
  }
  edits.push_back(crop);

  // Remove the padding after the last 1 bit, apply the edits from the back, and pad again.
  std::vector<uint8_t>& bits = b.bits();
  size_t stop = bits.size();
  while (stop > 0 && bits[stop - 1] == 0) --stop;
  if (stop == 0) {
    return false;
  }
  bits.resize(stop);
  for (const Edit& e : edits) {
    if (e.start + e.length > bits.size()) {
      return false;  // the fields lie in the padding: the parameter set is truncated
    }
  }
  for (const Edit& e : edits) {
    bits.erase(bits.begin() + e.start, bits.begin() + e.start + e.length);
    bits.insert(bits.begin() + e.start, e.bits.begin(), e.bits.end());
  }
  while (bits.size() % 8 != 0) bits.push_back(0);

  // Escape again: 00 00 followed by 00, 01, 02 or 03 gets a 03 in between.
  int zeros = 0;
  for (size_t i = 0; i < bits.size(); i += 8) {
    uint8_t byte = 0;
    for (int k = 0; k < 8; ++k) byte = static_cast<uint8_t>((byte << 1) | bits[i + k]);
    if (zeros >= 2 && byte <= 3) {
      out.push_back(3);
      zeros = 0;
    }
    out.push_back(byte);
    zeros = byte == 0 ? zeros + 1 : 0;
  }
  return true;
}

}  // namespace

HevcFix fixHevcSps(const uint8_t* data, size_t size, uint32_t width, uint32_t height,
                   std::vector<uint8_t>& out) {
  out.clear();
  HevcFix result = HevcFix::kNoSps;
  size_t copied = 0;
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
    while (end < size &&
           !(end + 2 < size && data[end] == 0 && data[end + 1] == 0 && data[end + 2] <= 1)) {
      ++end;
    }
    if (type == kNalSps) {
      std::vector<uint8_t> fixed;
      if (!fixSps(data + start, end - start, width, height, fixed)) {
        out.clear();
        return HevcFix::kUnsupported;
      }
      if (result == HevcFix::kNoSps) {
        out.reserve(size + 64);
        result = HevcFix::kFixed;
      }
      out.insert(out.end(), data + copied, data + start);
      out.insert(out.end(), fixed.begin(), fixed.end());
      copied = end;
    }
    i = end;
  }
  if (result == HevcFix::kFixed) {
    out.insert(out.end(), data + copied, data + size);
  }
  return result;
}

}  // namespace ml2rec
