#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "hevc_sps.h"

using ml2rec::fixHevcSps;
using ml2rec::HevcFix;

namespace {

// Parameter sets only, no picture data. ML2's encoder at 1440x1080, and libx265 at 640x480.
const char* kMl2Vps = "40010c01ffff216000000300b000000300000300992c09";
const char* kMl2Sps = "420101216000000300b00000030000030099a002e0801107cbb2e4908444b9948101010040";
const char* kMl2SpsFixed =
    "420101216000000300b00000030000030099a002e080110708cbb2e4908444b9958283028040";
const char* kMl2Pps = "4401e0f7c0cc90";
const char* kX265Sps =
    "42010101600000030090000003000003005aa0050201e165959a4932b9a830303020000003002000000303c1";
// kX265Sps-like, with video_signal_type_present_flag and vui_parameters_present_flag cleared.
const char* kX265SpsNoSignalType = "42010101600000030090000003000003005aa0050201e165959a4932bc04a004";
const char* kX265SpsNoVui = "42010101600000030090000003000003005aa0050201e165959a4932b405a004";

std::vector<uint8_t> annexB(const std::vector<const char*>& nals) {
  std::vector<uint8_t> out;
  for (const char* hex : nals) {
    out.insert(out.end(), {0, 0, 0, 1});
    for (const char* p = hex; *p != 0; p += 2) {
      out.push_back(static_cast<uint8_t>(std::stoi(std::string(p, 2), nullptr, 16)));
    }
  }
  return out;
}

HevcFix fix(const std::vector<uint8_t>& in, std::vector<uint8_t>& out, uint32_t w = 1440,
            uint32_t h = 1080) {
  return fixHevcSps(in.data(), in.size(), w, h, out);
}

std::string hex(const std::vector<uint8_t>& v, size_t from) {
  static const char* digits = "0123456789abcdef";
  std::string s;
  for (size_t i = from; i < v.size(); ++i) {
    s += digits[v[i] >> 4];
    s += digits[v[i] & 15];
  }
  return s;
}

}  // namespace

TEST(HevcSps, SetsTheCropAndTheColoursOfTheDevice) {
  const std::vector<uint8_t> in = annexB({kMl2Vps, kMl2Sps, kMl2Pps});
  std::vector<uint8_t> out;
  ASSERT_EQ(fix(in, out), HevcFix::kFixed);
  // ffmpeg's trace_headers reads from the SPS below: conf_win_right_offset 16 (32 luma columns),
  // video_full_range_flag 1, colour_primaries 5, transfer 6, matrix 5, and everything else as before.
  EXPECT_EQ(hex(out, 4 + 23 + 4),
            std::string(kMl2SpsFixed) + "00000001" + kMl2Pps);
}

TEST(HevcSps, IsTheSameWhenRunAgain) {
  std::vector<uint8_t> once, twice;
  for (const char* sps : {kMl2Sps, kX265Sps}) {
    const uint32_t w = sps == kMl2Sps ? 1440 : 640, h = sps == kMl2Sps ? 1080 : 480;
    ASSERT_EQ(fixHevcSps(annexB({sps}).data(), annexB({sps}).size(), w, h, once), HevcFix::kFixed);
    ASSERT_EQ(fixHevcSps(once.data(), once.size(), w, h, twice), HevcFix::kFixed);
    EXPECT_EQ(once, twice) << sps;
  }
}

TEST(HevcSps, AStreamWithoutPaddingKeepsItsCrop) {
  std::vector<uint8_t> out;
  const std::vector<uint8_t> in = annexB({kX265Sps});
  ASSERT_EQ(fix(in, out, 640, 480), HevcFix::kFixed);
  // Only the colour fields changed; the size of the parameter set is the same.
  EXPECT_EQ(out.size(), in.size());
}

TEST(HevcSps, FixesEverySpsAndKeepsTheRest) {
  const std::vector<uint8_t> slice = {0, 0, 0, 1, 0x26, 0x01, 0xaf, 1, 2, 3, 0, 0, 3, 1};
  std::vector<uint8_t> in = annexB({kMl2Vps, kMl2Sps, kMl2Pps, kMl2Sps, kMl2Pps});
  in.insert(in.end(), slice.begin(), slice.end());
  std::vector<uint8_t> out;
  ASSERT_EQ(fix(in, out), HevcFix::kFixed);
  EXPECT_EQ(out.size(), in.size() + 2);  // each SPS grew by one byte
  EXPECT_TRUE(std::equal(slice.begin(), slice.end(), out.end() - slice.size()));
}

TEST(HevcSps, LeavesOtherDataAlone) {
  for (const auto& nals : {std::vector<const char*>{kMl2Vps, kMl2Pps}, {"2601af12345678"}}) {
    const std::vector<uint8_t> in = annexB(nals);
    std::vector<uint8_t> out;
    EXPECT_EQ(fix(in, out), HevcFix::kNoSps);
    EXPECT_EQ(out, in);
  }
  std::vector<uint8_t> out;
  EXPECT_EQ(fixHevcSps(nullptr, 0, 1440, 1080, out), HevcFix::kNoSps);
  EXPECT_TRUE(out.empty());
}

TEST(HevcSps, KeepsAnSpsItCannotFix) {
  std::vector<uint8_t> out;
  for (const char* sps : {kX265SpsNoSignalType, kX265SpsNoVui}) {
    const std::vector<uint8_t> in = annexB({sps});
    EXPECT_EQ(fix(in, out, 640, 480), HevcFix::kUnsupported);
    EXPECT_EQ(out, in);
  }
  // A picture larger than the coded size cannot be cropped to.
  const std::vector<uint8_t> in = annexB({kMl2Sps});
  EXPECT_EQ(fix(in, out, 1600, 1080), HevcFix::kUnsupported);
  EXPECT_EQ(out, in);
  EXPECT_EQ(fix(in, out, 1441, 1080), HevcFix::kUnsupported);  // an odd number of chroma columns
  EXPECT_EQ(out, in);
}

TEST(HevcSps, SurvivesTruncatedAndCorruptData) {
  std::vector<uint8_t> out;
  for (const char* sps : {kMl2Sps, kX265Sps}) {
    const std::vector<uint8_t> whole = annexB({sps});
    for (size_t n = 0; n < whole.size(); ++n) {
      fix(std::vector<uint8_t>(whole.begin(), whole.begin() + n), out);
    }
    for (size_t bit = 0; bit < whole.size() * 8; ++bit) {
      std::vector<uint8_t> bad = whole;
      bad[bit / 8] ^= 1 << (bit % 8);
      fix(bad, out);
    }
  }
}
