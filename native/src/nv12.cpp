#include "nv12.h"

#include <cstdint>
#include <cstring>

namespace ml2rec {
namespace {

bool isInterleavedYuv420(const ml2rec_image_frame& f) {
  return f.pixel_format == ML2REC_PIXEL_YUV_420_888 && f.plane_data[1] != nullptr &&
         f.plane_data[2] != nullptr && f.plane_data_length[1] > 0 && f.plane_data_length[2] > 0 &&
         f.plane_pixel_stride[1] == 2 && f.plane_pixel_stride[2] == 2 &&
         f.plane_row_stride[1] == f.plane_row_stride[2] && f.plane_data[2] == f.plane_data[1] + 1;
}

}  // namespace

bool validNv12Input(const ml2rec_image_frame& f) {
  if (f.width < 2 || f.height < 2 || (f.width & 1u) != 0 || (f.height & 1u) != 0) {
    return false;
  }
  if (f.plane_data[0] == nullptr) {
    return false;
  }
  const uint64_t w = f.width;
  const uint64_t h = f.height;
  const uint64_t cw = w / 2;
  const uint64_t cr = h / 2;

  const uint64_t rs0 = f.plane_row_stride[0];
  const uint64_t ps0 = f.plane_pixel_stride[0];
  const uint64_t len0 = f.plane_data_length[0];
  if (rs0 < w || len0 < (h - 1) * rs0 + w) {
    return false;
  }

  if (f.pixel_format == ML2REC_PIXEL_NV12) {
    if (ps0 != 0 && ps0 != 1) return false;
    if (f.plane_data[1] == nullptr) return false;
    const uint64_t rs1 = f.plane_row_stride[1];
    const uint64_t ps1 = f.plane_pixel_stride[1];
    const uint64_t len1 = f.plane_data_length[1];
    if (ps1 != 0 && ps1 != 2) return false;
    return rs1 >= w && len1 >= (cr - 1) * rs1 + w;
  }

  if (f.pixel_format != ML2REC_PIXEL_YUV_420_888) {
    return false;
  }
  if (ps0 != 1 || f.plane_data[1] == nullptr || f.plane_data[2] == nullptr) {
    return false;
  }

  if (isInterleavedYuv420(f)) {
    const uint64_t rs1 = f.plane_row_stride[1];
    const uint64_t rs2 = f.plane_row_stride[2];
    const uint64_t len1 = f.plane_data_length[1];
    const uint64_t len2 = f.plane_data_length[2];
    // Android YUV_420_888 over NV12 reports each chroma plane up to its own last element
    // ((cr - 1) * rs + w - 1), so validate each plane independently without cross-plane subtraction.
    return rs1 >= w && len1 >= (cr - 1) * rs1 + (w - 1) && len2 >= (cr - 1) * rs2 + (w - 1);
  }

  for (int p = 1; p <= 2; ++p) {
    const uint64_t ps = f.plane_pixel_stride[p];
    const uint64_t rs = f.plane_row_stride[p];
    const uint64_t len = f.plane_data_length[p];
    if (ps == 0) return false;
    const uint64_t rowSpan = (cw - 1) * ps + 1;
    if (rs < rowSpan || len < (cr - 1) * rs + rowSpan) return false;
  }
  return true;
}

void copyToNv12(const ml2rec_image_frame& f, uint8_t* dst, uint32_t dstStride,
                uint32_t dstSliceHeight) {
  const size_t w = f.width;
  const size_t h = f.height;
  const size_t dstRow = dstStride;
  if (f.pixel_format == ML2REC_PIXEL_NV12 && dstRow == w && dstSliceHeight == h &&
      f.plane_row_stride[0] == w && f.plane_row_stride[1] == w &&
      f.plane_data[1] == f.plane_data[0] + w * h) {
    // Contiguous NV12 source and destination (such as LiveFrameRing -> ML2 HEVC encoder): one copy.
    std::memcpy(dst, f.plane_data[0], w * h * 3 / 2);
    return;
  }
  for (size_t y = 0; y < h; ++y) {
    std::memcpy(dst + y * dstRow, f.plane_data[0] + y * f.plane_row_stride[0], w);
  }
  uint8_t* uv = dst + dstRow * dstSliceHeight;
  const size_t chromaRows = h / 2;
  if (f.pixel_format == ML2REC_PIXEL_NV12) {
    for (size_t y = 0; y < chromaRows; ++y) {
      std::memcpy(uv + y * dstRow, f.plane_data[1] + y * f.plane_row_stride[1], w);
    }
    return;
  }
  if (isInterleavedYuv420(f)) {
    const size_t rs1 = f.plane_row_stride[1];
    const size_t rs2 = f.plane_row_stride[2];
    for (size_t y = 0; y + 1 < chromaRows; ++y) {
      std::memcpy(uv + y * dstRow, f.plane_data[1] + y * rs1, w);
    }
    // On the last row, plane 1's reported length ends on the last U byte; read the trailing V byte
    // from plane 2 to stay within each plane's bounds.
    const size_t last = chromaRows - 1;
    std::memcpy(uv + last * dstRow, f.plane_data[1] + last * rs1, w - 1);
    uv[last * dstRow + w - 1] = f.plane_data[2][last * rs2 + w - 2];
    return;
  }
  const size_t chromaCols = w / 2;
  for (size_t y = 0; y < chromaRows; ++y) {
    const uint8_t* u = f.plane_data[1] + y * f.plane_row_stride[1];
    const uint8_t* v = f.plane_data[2] + y * f.plane_row_stride[2];
    uint8_t* out = uv + y * dstRow;
    for (size_t x = 0; x < chromaCols; ++x) {
      out[2 * x] = u[x * f.plane_pixel_stride[1]];
      out[2 * x + 1] = v[x * f.plane_pixel_stride[2]];
    }
  }
}

}  // namespace ml2rec
