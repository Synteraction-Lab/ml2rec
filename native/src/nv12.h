// Validates and copies camera frames into NV12, the layout the encoder and live frames use.
#pragma once

#include <cstdint>

#include "ml2rec/ml2rec.h"

namespace ml2rec {

// Returns true iff `frame` has valid even dimensions (>= 2x2), supported pixel format,
// non-null planes, compatible strides and sufficient plane_data_length bounds.
bool validNv12Input(const ml2rec_image_frame& frame);

// Copies a validated YUV_420_888 or NV12 frame into an NV12 buffer whose Y rows are
// `dstStride` apart and whose interleaved U,V rows start `dstSliceHeight` rows after the Y plane.
void copyToNv12(const ml2rec_image_frame& frame, uint8_t* dst, uint32_t dstStride,
                uint32_t dstSliceHeight);

}  // namespace ml2rec
