// The C# mirrors (unity/.../NativeTypes.cs) are checked against ml2rec_struct_size() at start-up.
// These sizes pin the layout on x86-64 so an accidental change fails here first.
#include <gtest/gtest.h>


#include "ml2rec/ml2rec.h"

TEST(Abi, StructSizesAreStable) {
  EXPECT_EQ(ml2rec_struct_size(ML2REC_STRUCT_FRAME_INPUT), 48u);
  EXPECT_EQ(ml2rec_struct_size(ML2REC_STRUCT_STREAM_STATS), 48u);
  EXPECT_EQ(ml2rec_struct_size(ML2REC_STRUCT_XR_HANDLES), 32u);
  EXPECT_EQ(ml2rec_struct_size(999), 0u);
}

TEST(Abi, VersionIsOne) { EXPECT_EQ(ml2rec_abi_version(), 1u); }
