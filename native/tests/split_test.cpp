#include <gtest/gtest.h>

#include <unistd.h>

#include <cstdio>

#include <vrs/RecordFileReader.h>

#include "clock.h"
#include "session.h"
#include "test_config.h"

using namespace ml2rec;

TEST(Split, ALargeRecordingIsSeveralFiles) {
  const std::string path = ::testing::TempDir() + "ml2rec_split" + std::to_string(getpid()) + ".vrs";
  Session session({}, nullptr, 2);
  const auto config = test_config::Config().video(test_config::kCv, "encoded");
  ASSERT_EQ(session.configure(config.json().c_str()), ML2REC_OK);
  ASSERT_EQ(session.start(path), ML2REC_OK);
  const std::vector<uint8_t> payload(100000, 0x5a);
  for (int i = 0; i < 60; ++i) {
    ml2rec_encoded_frame f{};
    f.capture_t_ns = monotonicNs();
    f.data = payload.data();
    f.size = static_cast<uint32_t>(payload.size());
    f.is_keyframe = 1;
    ASSERT_EQ(session.writeEncoded(0, f), ML2REC_OK);
  }
  EXPECT_EQ(session.stop(), ML2REC_OK);
  vrs::RecordFileReader reader;
  ASSERT_EQ(reader.openFile(path), 0);
  EXPECT_EQ(reader.getFileChunks().size(), 3u);
  for (auto id : reader.getStreams()) {
    if (reader.getTag(id, "label") == "rgb_cv") {
      EXPECT_EQ(reader.getRecordCount(id, vrs::Record::Type::DATA), 60u);
    }
  }
  for (const char* part : {"", "_1", "_2"}) std::remove((path + part).c_str());
}
