#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

#include "hevc_sps.h"

using ml2rec::HevcRange;
using ml2rec::setHevcFullRange;

namespace {

// Parameter sets only, no picture data. ML2's encoder at 1440x1080, and libx265 at 640x480.
const char* kMl2Vps = "40010c01ffff216000000300b000000300000300992c09";
const char* kMl2Sps = "420101216000000300b00000030000030099a002e0801107cbb2e4908444b9948101010040";
const char* kMl2SpsFullRange =
    "420101216000000300b00000030000030099a002e0801107cbb2e4908444b9958101010040";
const char* kMl2Pps = "4401e0f7c0cc90";
const char* kX265Sps =
    "42010101600000030090000003000003005aa0050201e165959a4932b9a830303020000003002000000303c1";
const char* kX265SpsScalingLists =
    "42010101600000030090000003000003005aa0050201e165959a49395e04d010000003001000000301e080";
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

int changedBits(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
  int n = 0;
  for (size_t i = 0; i < a.size(); ++i) {
    n += __builtin_popcount(a[i] ^ b[i]);
  }
  return n;
}

}  // namespace

TEST(HevcSps, SetsTheRangeFlagAndNothingElse) {
  for (const char* sps : {kMl2Sps, kX265Sps, kX265SpsScalingLists}) {
    const std::vector<uint8_t> before = annexB({kMl2Vps, sps, kMl2Pps});
    std::vector<uint8_t> after = before;
    EXPECT_EQ(setHevcFullRange(after.data(), after.size()), HevcRange::kFull) << sps;
    EXPECT_EQ(changedBits(before, after), 1) << sps;
    // Setting it again changes nothing.
    std::vector<uint8_t> again = after;
    EXPECT_EQ(setHevcFullRange(again.data(), again.size()), HevcRange::kFull);
    EXPECT_EQ(again, after);
  }
}

TEST(HevcSps, SetsEverySpsInTheBuffer) {
  const std::vector<uint8_t> before = annexB({kMl2Sps, kMl2Pps, kMl2Sps, kMl2Pps});
  std::vector<uint8_t> after = before;
  EXPECT_EQ(setHevcFullRange(after.data(), after.size()), HevcRange::kFull);
  EXPECT_EQ(changedBits(before, after), 2);
}

TEST(HevcSps, MatchesTheBytesOfTheDevice) {
  std::vector<uint8_t> data = annexB({kMl2Sps});
  setHevcFullRange(data.data(), data.size());
  // ffmpeg's trace_headers reads video_full_range_flag = 1 from these bytes.
  EXPECT_EQ(data, annexB({kMl2SpsFullRange}));
}

TEST(HevcSps, LeavesOtherDataAlone) {
  for (const auto& nals : {std::vector<const char*>{kMl2Vps, kMl2Pps}, {"2601af12345678"}}) {
    const std::vector<uint8_t> before = annexB(nals);
    std::vector<uint8_t> after = before;
    EXPECT_EQ(setHevcFullRange(after.data(), after.size()), HevcRange::kNoSps);
    EXPECT_EQ(after, before);
  }
  EXPECT_EQ(setHevcFullRange(nullptr, 0), HevcRange::kNoSps);
}

TEST(HevcSps, ReportsAnSpsWithoutARangeFlag) {
  for (const char* sps : {kX265SpsNoSignalType, kX265SpsNoVui}) {
    const std::vector<uint8_t> before = annexB({sps});
    std::vector<uint8_t> after = before;
    EXPECT_EQ(setHevcFullRange(after.data(), after.size()), HevcRange::kUnsupported);
    EXPECT_EQ(after, before);
  }
}

TEST(HevcSps, SurvivesTruncatedAndCorruptData) {
  for (const char* sps : {kMl2Sps, kX265Sps, kX265SpsScalingLists}) {
    const std::vector<uint8_t> whole = annexB({sps});
    for (size_t n = 0; n < whole.size(); ++n) {
      std::vector<uint8_t> cut(whole.begin(), whole.begin() + n);
      setHevcFullRange(cut.data(), cut.size());
    }
    for (size_t bit = 0; bit < whole.size() * 8; ++bit) {
      std::vector<uint8_t> bad = whole;
      bad[bit / 8] ^= 1 << (bit % 8);
      setHevcFullRange(bad.data(), bad.size());
    }
  }
}
