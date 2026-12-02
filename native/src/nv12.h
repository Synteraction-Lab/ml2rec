// Copies camera frames into NV12, the layout the encoder and the app's live frames use.
#pragma once

#include <cstdint>

namespace ml2rec {

// Copies a YUV_420_888 or NV12 frame (ml2rec_pixel_format) into an NV12 buffer whose Y rows are
// `dstStride` apart and whose interleaved U,V rows start `dstSliceHeight` rows after the Y plane.
void copyToNv12(const uint8_t* const planes[3], const uint32_t rowStride[3],
                const uint32_t pixelStride[3], uint32_t width, uint32_t height, uint8_t* dst,
                uint32_t dstStride, uint32_t dstSliceHeight, uint32_t pixelFormat);

}  // namespace ml2rec
