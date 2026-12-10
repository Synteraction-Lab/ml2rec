#include <gtest/gtest.h>

#include <cstdint>
#include <initializer_list>
#include <vector>

#include "ml2rec/ml2rec.h"
#include "nv12.h"

namespace {

constexpr uint32_t kW = 6, kH = 4;

struct PlaneSpec {
  const uint8_t* data;
  uint32_t rowStride;
  uint32_t pixelStride;
  uint32_t length;
};

ml2rec_image_frame makeFrame(uint32_t width, uint32_t height, uint32_t format,
                             std::initializer_list<PlaneSpec> planes) {
  ml2rec_image_frame f{};
  f.width = width;
  f.height = height;
  f.pixel_format = format;
  size_t i = 0;
  for (const PlaneSpec& p : planes) {
    f.plane_data[i] = p.data;
    f.plane_row_stride[i] = p.rowStride;
    f.plane_pixel_stride[i] = p.pixelStride;
    f.plane_data_length[i] = p.length;
    ++i;
  }
  return f;
}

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
  const ml2rec_image_frame f = makeFrame(kW, kH, ML2REC_PIXEL_YUV_420_888,
                                         {
                                             {y.data(), rowStride, 1, static_cast<uint32_t>(y.size())},
                                             {u.data(), chromaStride, 1, static_cast<uint32_t>(u.size())},
                                             {v.data(), chromaStride, 1, static_cast<uint32_t>(v.size())},
                                         });
  ASSERT_TRUE(ml2rec::validNv12Input(f));
  std::vector<uint8_t> out(kW * kH * 3 / 2, 0);
  ml2rec::copyToNv12(f, out.data(), kW, kH);
  EXPECT_EQ(out, expected(kW, kH));
}

TEST(Nv12, CopiesInterleavedChromaWithExactAndroidPlaneLengths) {
  const uint32_t rowStride = 7;
  // Exact Android AImage length for interleaved NV12-backed YUV_420_888:
  // plane 1 ends on the last U byte ((cr - 1) * rs + w - 1), plane 2 starts at plane 1 + 1 and
  // ends on the last V byte with the exact same reported length.
  const uint32_t chromaRows = kH / 2;
  const uint32_t exactAndroidLen = (chromaRows - 1) * rowStride + kW - 1;
  std::vector<uint8_t> y = lumaWithPadding(rowStride);
  std::vector<uint8_t> uv(exactAndroidLen + 1, 0xee);
  for (uint32_t r = 0; r < chromaRows; ++r)
    for (uint32_t x = 0; x < kW / 2; ++x) {
      uv[r * rowStride + 2 * x] = uAt(x, r);
      uv[r * rowStride + 2 * x + 1] = vAt(x, r);
    }
  const ml2rec_image_frame f = makeFrame(kW, kH, ML2REC_PIXEL_YUV_420_888,
                                         {
                                             {y.data(), rowStride, 1, static_cast<uint32_t>(y.size())},
                                             {uv.data(), rowStride, 2, exactAndroidLen},
                                             {uv.data() + 1, rowStride, 2, exactAndroidLen},
                                         });
  ASSERT_TRUE(ml2rec::validNv12Input(f));

  const uint32_t stride = 8, sliceHeight = 6;
  std::vector<uint8_t> out(stride * sliceHeight * 3 / 2, 0);
  ml2rec::copyToNv12(f, out.data(), stride, sliceHeight);
  EXPECT_EQ(out, expected(stride, sliceHeight));

  // One byte shorter on either chroma plane must be rejected.
  ml2rec_image_frame shortU = f;
  shortU.plane_data_length[1] = exactAndroidLen - 1;
  EXPECT_FALSE(ml2rec::validNv12Input(shortU));
  ml2rec_image_frame shortV = f;
  shortV.plane_data_length[2] = exactAndroidLen - 1;
  EXPECT_FALSE(ml2rec::validNv12Input(shortV));
}

TEST(Nv12, CopiesInterleavedSingleChromaRowAndNv21AndPureNv12) {
  // Single chroma row (height == 2) with exact Android length (w - 1).
  std::vector<uint8_t> y2(kW * 2, 42);
  std::vector<uint8_t> uv2(kW, 0);
  for (uint32_t x = 0; x < kW / 2; ++x) {
    uv2[2 * x] = static_cast<uint8_t>(10 + x);
    uv2[2 * x + 1] = static_cast<uint8_t>(20 + x);
  }
  const ml2rec_image_frame h2 = makeFrame(kW, 2, ML2REC_PIXEL_YUV_420_888,
                                          {
                                              {y2.data(), kW, 1, static_cast<uint32_t>(y2.size())},
                                              {uv2.data(), kW, 2, kW - 1},
                                              {uv2.data() + 1, kW, 2, kW - 1},
                                          });
  ASSERT_TRUE(ml2rec::validNv12Input(h2));
  std::vector<uint8_t> out2(kW * 3, 0);
  ml2rec::copyToNv12(h2, out2.data(), kW, 2);
  for (uint32_t i = 0; i < kW; ++i) EXPECT_EQ(out2[kW * 2 + i], uv2[i]);

  // NV21 (V precedes U: plane_data[1] == plane_data[2] + 1) takes the generic chroma loop.
  std::vector<uint8_t> y = lumaWithPadding(kW);
  std::vector<uint8_t> vu(kW * kH / 2, 0);
  for (uint32_t r = 0; r < kH / 2; ++r)
    for (uint32_t x = 0; x < kW / 2; ++x) {
      vu[r * kW + 2 * x] = vAt(x, r);
      vu[r * kW + 2 * x + 1] = uAt(x, r);
    }
  const uint32_t nv21Len = (kH / 2 - 1) * kW + kW - 1;
  const ml2rec_image_frame nv21 = makeFrame(kW, kH, ML2REC_PIXEL_YUV_420_888,
                                            {
                                                {y.data(), kW, 1, static_cast<uint32_t>(y.size())},
                                                {vu.data() + 1, kW, 2, nv21Len},
                                                {vu.data(), kW, 2, nv21Len},
                                            });
  ASSERT_TRUE(ml2rec::validNv12Input(nv21));
  std::vector<uint8_t> outNv21(kW * kH * 3 / 2, 0);
  ml2rec::copyToNv12(nv21, outNv21.data(), kW, kH);
  EXPECT_EQ(outNv21, expected(kW, kH));

  // Pure ML2REC_PIXEL_NV12 allows plane_data[2] == nullptr and pixel strides 0 or 1/2.
  std::vector<uint8_t> uv(kW * kH / 2, 0);
  for (uint32_t r = 0; r < kH / 2; ++r)
    for (uint32_t x = 0; x < kW / 2; ++x) {
      uv[r * kW + 2 * x] = uAt(x, r);
      uv[r * kW + 2 * x + 1] = vAt(x, r);
    }
  const ml2rec_image_frame pure = makeFrame(kW, kH, ML2REC_PIXEL_NV12,
                                            {
                                                {y.data(), kW, 0, static_cast<uint32_t>(y.size())},
                                                {uv.data(), kW, 0, static_cast<uint32_t>(uv.size())},
                                            });
  ASSERT_TRUE(ml2rec::validNv12Input(pure));
  std::vector<uint8_t> outPure(kW * kH * 3 / 2, 0);
  ml2rec::copyToNv12(pure, outPure.data(), kW, kH);
  EXPECT_EQ(outPure, expected(kW, kH));
}

TEST(Nv12, RejectsInvalidDimensionsStridesFormatsAndNullPlanes) {
  std::vector<uint8_t> y(kW * kH, 1), u(kW * kH / 4, 2), v(kW * kH / 4, 3);
  const ml2rec_image_frame base = makeFrame(kW, kH, ML2REC_PIXEL_YUV_420_888,
                                            {
                                                {y.data(), kW, 1, static_cast<uint32_t>(y.size())},
                                                {u.data(), kW / 2, 1, static_cast<uint32_t>(u.size())},
                                                {v.data(), kW / 2, 1, static_cast<uint32_t>(v.size())},
                                            });
  ASSERT_TRUE(ml2rec::validNv12Input(base));

  auto checkInvalid = [&](auto mutate) {
    ml2rec_image_frame bad = base;
    mutate(bad);
    EXPECT_FALSE(ml2rec::validNv12Input(bad));
  };
  checkInvalid([](auto& f) { f.width = 0; });
  checkInvalid([](auto& f) { f.height = 1; });
  checkInvalid([](auto& f) { f.width = 5; });
  checkInvalid([](auto& f) { f.height = 3; });
  checkInvalid([](auto& f) { f.pixel_format = 99; });
  checkInvalid([](auto& f) { f.plane_data[0] = nullptr; });
  checkInvalid([](auto& f) { f.plane_data[2] = nullptr; });
  checkInvalid([](auto& f) { f.plane_row_stride[0] = kW - 1; });
  checkInvalid([](auto& f) { f.plane_data_length[0] -= 1; });
  checkInvalid([](auto& f) { f.plane_pixel_stride[1] = 0; });
  checkInvalid([](auto& f) { f.plane_row_stride[2] = kW / 2 - 1; });
  checkInvalid([](auto& f) { f.plane_data_length[2] -= 1; });
  // Interleaved pointer match with mismatched chroma row stride must not take fast path
  // and must fail planar validation if length is insufficient for pixel_stride == 2.
  checkInvalid([](auto& f) {
    f.plane_data[2] = f.plane_data[1] + 1;
    f.plane_pixel_stride[1] = f.plane_pixel_stride[2] = 2;
    f.plane_row_stride[1] = kW;
    f.plane_row_stride[2] = kW + 2;
  });
}
