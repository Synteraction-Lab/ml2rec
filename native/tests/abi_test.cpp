// The C# mirrors (unity/.../NativeTypes.cs) are checked against ml2rec_struct_size() at start-up.
// These sizes pin the layout on x86-64 so an accidental change fails here first.
#include <gtest/gtest.h>

#include <cstddef>

#include "ml2rec/ml2rec.h"

TEST(Abi, StructSizesAreStable) {
  EXPECT_EQ(ml2rec_struct_size(ML2REC_STRUCT_IMAGE_FRAME), 152u);
  EXPECT_EQ(ml2rec_struct_size(ML2REC_STRUCT_ENCODED_FRAME), 40u);
  EXPECT_EQ(ml2rec_struct_size(ML2REC_STRUCT_FRAME_INPUT), 48u);
  EXPECT_EQ(ml2rec_struct_size(ML2REC_STRUCT_STREAM_STATS), 64u);
  EXPECT_EQ(ml2rec_struct_size(ML2REC_STRUCT_HEALTH), 24u);
  EXPECT_EQ(ml2rec_struct_size(ML2REC_STRUCT_GAZE_SAMPLE), 80u);
  EXPECT_EQ(ml2rec_struct_size(ML2REC_STRUCT_XR_HANDLES), 32u);
  EXPECT_EQ(ml2rec_struct_size(ML2REC_STRUCT_LIVE_FRAME), 256u);
  EXPECT_EQ(ml2rec_struct_size(ML2REC_STRUCT_LIVE_FRAME_STATS), 40u);
  EXPECT_EQ(ml2rec_struct_size(ML2REC_STRUCT_DEVICE_STATUS), 32u);
  EXPECT_EQ(ml2rec_struct_size(999), 0u);
}

TEST(Abi, ImageFrameOffsets) {
  EXPECT_EQ(offsetof(ml2rec_image_frame, plane_data), 16u);
  EXPECT_EQ(offsetof(ml2rec_image_frame, plane_row_stride), 40u);
  EXPECT_EQ(offsetof(ml2rec_image_frame, width), 64u);
  EXPECT_EQ(offsetof(ml2rec_image_frame, intrinsics), 84u);
  EXPECT_EQ(offsetof(ml2rec_image_frame, exposure_s), 136u);
}

TEST(Abi, LiveFrameOffsets) {
  EXPECT_EQ(offsetof(ml2rec_live_frame, data), 48u);
  EXPECT_EQ(offsetof(ml2rec_live_frame, intrinsics), 72u);
  EXPECT_EQ(offsetof(ml2rec_live_frame, exposure_s), 120u);
  EXPECT_EQ(offsetof(ml2rec_live_frame, t_mlworld_camera_txyz_m), 144u);
  EXPECT_EQ(offsetof(ml2rec_live_frame, t_world_camera_qxyzw), 240u);
}

TEST(Abi, VersionIsTwelve) { EXPECT_EQ(ml2rec_abi_version(), 12u); }
