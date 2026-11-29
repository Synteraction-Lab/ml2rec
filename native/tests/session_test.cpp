#include <gtest/gtest.h>

#include <signal.h>
#include <sys/resource.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

#include <vrs/DataLayout.h>
#include <vrs/RecordFileReader.h>
#include <vrs/RecordFormatStreamPlayer.h>

#include "ml2rec/ml2rec.h"

namespace {

std::string tempPath(const char* name) {
  return std::string(::testing::TempDir()) + name + std::to_string(getpid()) + ".vrs";
}

struct Counts {
  std::map<vrs::StreamId, int> data;
  // Record times per stream, by record type.
  std::map<vrs::StreamId, std::vector<double>> dataTimes;
  std::map<vrs::StreamId, double> configTime;
};

class Collector : public vrs::RecordFormatStreamPlayer {
 public:
  explicit Collector(Counts& c) : c_(c) {}
  bool processRecordHeader(const vrs::CurrentRecord& r, vrs::DataReference& ref) override {
    if (r.recordType == vrs::Record::Type::CONFIGURATION) {
      c_.configTime.emplace(r.streamId, r.timestamp);  // the first one
    } else if (r.recordType == vrs::Record::Type::DATA) {
      c_.dataTimes[r.streamId].push_back(r.timestamp);
    }
    return RecordFormatStreamPlayer::processRecordHeader(r, ref);
  }

 private:
  Counts& c_;
};

}  // namespace

TEST(Session, WritesEveryStreamAndReadsBack) {
  const std::string path = tempPath("ml2rec_session");
  ml2rec_session* s = nullptr;
  ASSERT_EQ(ml2rec_session_create(&s), ML2REC_OK);
  ASSERT_EQ(ml2rec_session_start(s, path.c_str()), ML2REC_OK);

  for (int i = 0; i < 30; ++i) {
    ml2rec_frame_input in{};
    in.unity_frame_count = i;
    ASSERT_EQ(ml2rec_session_write_frame(s, &in), ML2REC_OK);
    std::this_thread::sleep_for(std::chrono::milliseconds(16));
  }
  ASSERT_EQ(ml2rec_session_stop(s), ML2REC_OK);
  ml2rec_session_destroy(s);

  vrs::RecordFileReader reader;
  ASSERT_EQ(reader.openFile(path), 0);
  EXPECT_EQ(reader.getTag("device_type"), "MagicLeap2");
  Counts counts;
  std::vector<std::unique_ptr<Collector>> players;
  for (auto id : reader.getStreams()) {
    players.push_back(std::make_unique<Collector>(counts));
    reader.setStreamPlayer(id, players.back().get());
    counts.data[id] = static_cast<int>(reader.getRecordCount(id, vrs::Record::Type::DATA));
  }
  reader.readAllRecords();
  auto count = [&](vrs::RecordableTypeId type, const std::string& flavor = {}) {
    int n = 0;
    for (auto& [id, c] : counts.data) {
      if (id.getTypeId() == type && reader.getFlavor(id) == flavor) n += c;
    }
    return n;
  };
  for (auto& [id, times] : counts.dataTimes) {
    EXPECT_GE(times.front(), counts.configTime[id]) << reader.getFlavor(id);
  }
  EXPECT_EQ(count(vrs::RecordableTypeId::EventRecordableClass, "ml2rec/unity_frame"), 30);
  EXPECT_GE(count(vrs::RecordableTypeId::TimeRecordableClass, "magicleap2/time"), 4);
  std::remove(path.c_str());
}

TEST(Session, StopsOnAnotherThreadWhileStatsAreRead) {
  const std::string path = tempPath("ml2rec_stop");
  ml2rec_session* s = nullptr;
  ASSERT_EQ(ml2rec_session_create(&s), ML2REC_OK);
  ASSERT_EQ(ml2rec_session_start(s, path.c_str()), ML2REC_OK);
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  std::atomic<int> result{1};
  std::thread stopper([&] { result = ml2rec_session_stop(s); });
  ml2rec_stream_stats st{};
  ml2rec_frame_input in{};
  while (result == 1) {
    for (int32_t i = 0; i < ml2rec_session_stream_count(s); ++i) {
      EXPECT_EQ(ml2rec_session_get_stats(s, i, &st), ML2REC_OK);
    }
  }
  stopper.join();
  EXPECT_EQ(result.load(), ML2REC_OK);
  EXPECT_EQ(ml2rec_session_write_frame(s, &in), ML2REC_ERR_STATE);
  ml2rec_session_destroy(s);

  vrs::RecordFileReader reader;
  EXPECT_EQ(reader.openFile(path), 0);
  EXPECT_FALSE(reader.getIndex().empty());
  std::remove(path.c_str());
}

TEST(Session, RejectsConfigurationAfterStart) {
  const std::string path = tempPath("ml2rec_state");
  ml2rec_session* s = nullptr;
  ASSERT_EQ(ml2rec_session_create(&s), ML2REC_OK);
  ASSERT_EQ(ml2rec_session_start(s, path.c_str()), ML2REC_OK);
  EXPECT_EQ(ml2rec_session_set_tag(s, "late", "x"), ML2REC_ERR_STATE);
  EXPECT_EQ(ml2rec_session_stop(s), ML2REC_OK);
  EXPECT_EQ(ml2rec_session_stop(s), ML2REC_ERR_STATE);
  ml2rec_session_destroy(s);
  std::remove(path.c_str());
}
