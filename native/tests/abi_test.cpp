// The C# mirrors (unity/.../NativeTypes.cs) are checked against ml2rec_struct_size() at start-up.
// These sizes pin the layout on x86-64 so an accidental change fails here first.
#include <gtest/gtest.h>

#include <cstddef>

#include "ml2rec/ml2rec.h"

TEST(Abi, StructSizesAreStable) {
  EXPECT_EQ(ml2rec_struct_size(ML2REC_STRUCT_VIDEO_CONFIG), 56u);
  EXPECT_EQ(ml2rec_struct_size(ML2REC_STRUCT_IMAGE_FRAME), 160u);
  EXPECT_EQ(ml2rec_struct_size(ML2REC_STRUCT_ENCODED_FRAME), 40u);
  EXPECT_EQ(ml2rec_struct_size(ML2REC_STRUCT_FRAME_INPUT), 48u);
  EXPECT_EQ(ml2rec_struct_size(ML2REC_STRUCT_STREAM_STATS), 48u);
  EXPECT_EQ(ml2rec_struct_size(ML2REC_STRUCT_XR_HANDLES), 32u);
  EXPECT_EQ(ml2rec_struct_size(ML2REC_STRUCT_DUMMY_CONFIG), 8u);
  EXPECT_EQ(ml2rec_struct_size(999), 0u);
}

TEST(Abi, ImageFrameOffsets) {
  EXPECT_EQ(offsetof(ml2rec_image_frame, plane_data), 16u);
  EXPECT_EQ(offsetof(ml2rec_image_frame, plane_row_stride), 40u);
  EXPECT_EQ(offsetof(ml2rec_image_frame, width), 76u);
  EXPECT_EQ(offsetof(ml2rec_image_frame, intrinsics), 96u);
  EXPECT_EQ(offsetof(ml2rec_image_frame, exposure_s), 144u);
}

TEST(Abi, VersionIsOne) { EXPECT_EQ(ml2rec_abi_version(), 1u); }
