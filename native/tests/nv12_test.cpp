#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

#include "ml2rec/ml2rec.h"
#include "nv12.h"

namespace {

constexpr uint32_t kW = 6, kH = 4;

uint8_t yAt(uint32_t x, uint32_t y) { return static_cast<uint8_t>(10 * y + x); }
uint8_t uAt(uint32_t x, uint32_t y) { return static_cast<uint8_t>(100 + 10 * y + x); }
uint8_t vAt(uint32_t x, uint32_t y) { return static_cast<uint8_t>(200 + 10 * y + x); }

// The packed NV12 picture every source must give.
std::vector<uint8_t> expected(uint32_t stride, uint32_t sliceHeight) {
  std::vector<uint8_t> out(stride * sliceHeight * 3 / 2, 0);
  for (uint32_t y = 0; y < kH; ++y)
    for (uint32_t x = 0; x < kW; ++x) out[y * stride + x] = yAt(x, y);
  for (uint32_t y = 0; y < kH / 2; ++y)
    for (uint32_t x = 0; x < kW / 2; ++x) {
      out[stride * sliceHeight + y * stride + 2 * x] = uAt(x, y);
      out[stride * sliceHeight + y * stride + 2 * x + 1] = vAt(x, y);
    }
  return out;
}

std::vector<uint8_t> lumaWithPadding(uint32_t rowStride) {
  std::vector<uint8_t> y(rowStride * kH, 0xee);
  for (uint32_t r = 0; r < kH; ++r)
    for (uint32_t x = 0; x < kW; ++x) y[r * rowStride + x] = yAt(x, r);
  return y;
}

}  // namespace

TEST(Nv12, CopiesPlanarChromaWithStrides) {
  const uint32_t rowStride = 8, chromaStride = 5;
  std::vector<uint8_t> y = lumaWithPadding(rowStride), u(chromaStride * kH / 2, 0xee), v = u;
  for (uint32_t r = 0; r < kH / 2; ++r)
    for (uint32_t x = 0; x < kW / 2; ++x) {
      u[r * chromaStride + x] = uAt(x, r);
      v[r * chromaStride + x] = vAt(x, r);
    }
  const uint8_t* planes[3] = {y.data(), u.data(), v.data()};
  const uint32_t rows[3] = {rowStride, chromaStride, chromaStride}, pixels[3] = {1, 1, 1};
  std::vector<uint8_t> out(kW * kH * 3 / 2, 0);
  ml2rec::copyToNv12(planes, rows, pixels, kW, kH, out.data(), kW, kH, ML2REC_PIXEL_YUV_420_888);
  EXPECT_EQ(out, expected(kW, kH));
}

TEST(Nv12, CopiesInterleavedChromaIntoAPaddedBuffer) {
  const uint32_t rowStride = 7;
  std::vector<uint8_t> y = lumaWithPadding(rowStride), uv(rowStride * kH / 2, 0xee);
  for (uint32_t r = 0; r < kH / 2; ++r)
    for (uint32_t x = 0; x < kW / 2; ++x) {
      uv[r * rowStride + 2 * x] = uAt(x, r);
      uv[r * rowStride + 2 * x + 1] = vAt(x, r);
    }
  // Android's YUV_420_888 view of NV12: V starts one byte after U, two bytes per pixel.
  const uint8_t* planes[3] = {y.data(), uv.data(), uv.data() + 1};
  const uint32_t rows[3] = {rowStride, rowStride, rowStride}, pixels[3] = {1, 2, 2};
  const uint32_t stride = 8, sliceHeight = 6;
  std::vector<uint8_t> out(stride * sliceHeight * 3 / 2, 0);
  ml2rec::copyToNv12(planes, rows, pixels, kW, kH, out.data(), stride, sliceHeight,
                     ML2REC_PIXEL_YUV_420_888);
  EXPECT_EQ(out, expected(stride, sliceHeight));
}
