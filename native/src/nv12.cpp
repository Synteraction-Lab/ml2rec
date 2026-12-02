#include "nv12.h"

#include <cstring>

#include "ml2rec/ml2rec.h"

namespace ml2rec {

void copyToNv12(const uint8_t* const planes[3], const uint32_t rowStride[3],
                const uint32_t pixelStride[3], uint32_t width, uint32_t height, uint8_t* dst,
                uint32_t dstStride, uint32_t dstSliceHeight, uint32_t pixelFormat) {
  for (uint32_t y = 0; y < height; ++y) {
    std::memcpy(dst + y * dstStride, planes[0] + y * rowStride[0], width);
  }
  uint8_t* uv = dst + dstStride * dstSliceHeight;
  const uint32_t chromaRows = height / 2;
  if (pixelFormat == ML2REC_PIXEL_NV12 ||
      (pixelStride[1] == 2 && planes[2] == planes[1] + 1)) {
    // Already interleaved U,V: copy rows.
    for (uint32_t y = 0; y < chromaRows; ++y) {
      std::memcpy(uv + y * dstStride, planes[1] + y * rowStride[1], width);
    }
    return;
  }
  for (uint32_t y = 0; y < chromaRows; ++y) {
    const uint8_t* u = planes[1] + y * rowStride[1];
    const uint8_t* v = planes[2] + y * rowStride[2];
    uint8_t* out = uv + y * dstStride;
    for (uint32_t x = 0; x < width / 2; ++x) {
      out[2 * x] = u[x * pixelStride[1]];
      out[2 * x + 1] = v[x * pixelStride[2]];
    }
  }
}

}  // namespace ml2rec
