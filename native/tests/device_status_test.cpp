#include "fake_device_status.h"
#include "xr_recording.h"

namespace {

struct Rows : vrs::RecordFormatStreamPlayer {
  std::vector<int64_t> times, free;
  std::vector<float> percent;
  std::vector<int32_t> dimmer;
  bool onDataLayoutRead(const vrs::CurrentRecord& r, size_t, vrs::DataLayout& dl) override {
    if (r.recordType == vrs::Record::Type::DATA) {
      times.push_back(dl.findDataPieceValue<int64_t>("capture_timestamp_ns")->get());
      free.push_back(dl.findDataPieceValue<int64_t>("free_storage_bytes")->get());
      percent.push_back(dl.findDataPieceValue<float>("battery_percent")->get());
      dimmer.push_back(dl.findDataPieceValue<int32_t>("dimmer_level")->get());
    }
    return true;
  }
};

class DeviceStatusTest : public XrRecording {};

TEST_F(DeviceStatusTest, IsReadAtTheStartAndEveryFiveSeconds) {
  create(test_config::Config().stream("device_status"));
  fake_device_status::reads = 0;
  ASSERT_EQ(ml2rec_session_start(s_, path_.c_str()), ML2REC_OK);
  clock_.waitForSleepers(1);
  const int64_t t0 = ml2rec_clock_monotonic_ns();
  clock_.advanceMs(17500);
  EXPECT_EQ(stats("device_status").state, ML2REC_STREAM_RUNNING);
  stop();
  const Rows rows = read<Rows>("device_status");
  ASSERT_EQ(rows.times.size(), 4u);
  for (size_t i = 0; i < 4; ++i) {
    EXPECT_NEAR(static_cast<double>(rows.times[i] - t0) * 1e-9, 5.0 * static_cast<double>(i), 0.01);
    EXPECT_EQ(rows.percent[i], 90.0f - static_cast<float>(i));
    EXPECT_EQ(rows.dimmer[i], -1);
    EXPECT_GT(rows.free[i], 0);
  }
  EXPECT_EQ(fake_device_status::reads, 4);
}

TEST_F(DeviceStatusTest, PreflightRefusesStartWhenFreeStorageIsLow) {
  const fake_device_status::Reset reset;
  create(test_config::Config().stream("device_status"));
  fake_device_status::freeStorageOverride = 64LL << 20;
  EXPECT_EQ(ml2rec_session_start(s_, path_.c_str()), ML2REC_ERR_IO);
  EXPECT_NE(std::string(ml2rec_last_error()).find("not enough free storage"), std::string::npos)
      << ml2rec_last_error();
  EXPECT_NE(std::remove(path_.c_str()), 0) << "preflight created a file";

  // Once space is available, the same configured session can still start.
  fake_device_status::freeStorageOverride = fake_device_status::kUseRealFreeStorage;
  EXPECT_GT(ml2rec::freeStorageBytes(path_.c_str()), 0);
  ASSERT_EQ(ml2rec_session_start(s_, path_.c_str()), ML2REC_OK);
  stop();
}

}  // namespace
