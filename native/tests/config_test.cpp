#include <gtest/gtest.h>

#include <rapidjson/document.h>

#include <string>

#include "ml2rec/ml2rec.h"
#include "test_config.h"
#include "video_config.h"

namespace {

// The status, and what ml2rec_last_error says after its "session_configure: ".
std::pair<int32_t, std::string> configure(const std::string& json) {
  ml2rec_session* s = nullptr;
  EXPECT_EQ(ml2rec_session_create(&s), ML2REC_OK);
  const int32_t status = ml2rec_session_configure(s, json.c_str());
  const std::string error = status == ML2REC_OK ? "" : ml2rec_last_error();
  ml2rec_session_destroy(s);
  const std::string what = "session_configure: ";
  return {status, error.compare(0, what.size(), what) == 0 ? error.substr(what.size()) : error};
}

std::string streams(const std::string& s) { return "{\"version\": 1, \"streams\": {" + s + "}}"; }

constexpr char kCv[] =
    "\"rgb_cv\": {\"width\": 1440, \"height\": 1080, \"fps\": 30, \"bitrate_bps\": 0, "
    "\"keyframe_interval_frames\": 0, \"live_frame_interval_frames\": 0";

}  // namespace

TEST(Config, TakesAStreamsOptions) {
  EXPECT_EQ(configure(streams("")).first, ML2REC_OK);
  EXPECT_EQ(configure(streams("\"head_pose\": {\"rate_hz\": 500}, \"eye_gaze\": {}")).first, ML2REC_OK);
  EXPECT_EQ(configure(streams(std::string(kCv) + "}")).first, ML2REC_OK);
  EXPECT_EQ(configure(streams(std::string(kCv) + ", \"source\": \"buffer\"}")).first, ML2REC_OK);
}

TEST(Config, ReadsNoOtherTopLevelKey) {
  EXPECT_EQ(configure("{\"version\": 1, \"streams\": {}, \"added\": [{\"stream\": 1}]}").first, ML2REC_OK);
}

TEST(Config, NamesTheKeyThatIsWrong) {
  const struct {
    std::string json;
    std::string error;
  } cases[] = {
      {"", "not JSON: The document is empty. at byte 0"},
      {"{", "not JSON: Missing a name for object member. at byte 1"},
      {"[]", "not an object"},
      {"{\"streams\": {}}", "version: must be 1"},
      {"{\"version\": 2, \"streams\": {}}", "version: must be 1"},
      {"{\"version\": 1}", "streams: missing"},
      {"{\"version\": 1, \"streams\": []}", "streams: not an object"},
      {streams("\"eye_gaze\": 1"), "streams.eye_gaze: not an object"},
      {streams("\"lidar\": {}"), "streams.lidar: no such stream"},
      {streams("\"eye_gaze\": {}, \"eye_gaze\": {}"), "streams.eye_gaze: given twice"},
      {streams("\"eye_gaze\": {\"rate_hz\": 1}"), "streams.eye_gaze.rate_hz: unknown"},
      {streams("\"head_pose\": {}"), "streams.head_pose.rate_hz: missing"},
      {streams("\"head_pose\": {\"rate_hz\": 60, \"rate_hz\": 90}"), "streams.head_pose.rate_hz: given twice"},
      {streams("\"head_pose\": {\"rate_hz\": \"60\"}"),
       "streams.head_pose.rate_hz: must be a number from 1 to 1000"},
      {streams(std::string(kCv) + ", \"source\": \"mlcamera\"}"),
       "streams.rgb_cv.source: must be one of camera2 buffer encoded"},
      {streams(std::string(kCv) + ", \"capture_mode\": \"mixed_reality\"}"),
       "streams.rgb_cv.capture_mode: unknown"},
      {streams("\"rgb_mr\": {\"width\": 1440.5}"), "streams.rgb_mr.width: must be an integer from 16 to 4096"},
      {streams("\"rgb_mr\": {\"width\": -1}"), "streams.rgb_mr.width: must be an integer from 16 to 4096"},
  };
  for (const auto& c : cases) {
    const auto [status, error] = configure(c.json);
    EXPECT_EQ(status, ML2REC_ERR_INVALID_ARG) << c.json;
    EXPECT_EQ(error, c.error) << c.json;
  }
}

TEST(Config, SurvivesADocumentNestedTooDeep) {
  EXPECT_EQ(configure(std::string(1 << 20, '[')).first, ML2REC_ERR_INVALID_ARG);
}

TEST(Config, HeadPoseRateHasLimits) {
  for (const char* rate : {"0", "-1", "0.5", "1000.5", "1e300", "NaN"}) {
    EXPECT_EQ(configure(streams(std::string("\"head_pose\": {\"rate_hz\": ") + rate + "}")).first,
              ML2REC_ERR_INVALID_ARG)
        << rate;
  }
}

TEST(Config, VideoRequiresEvenDimensions) {
  const auto oddW = configure(
      streams("\"rgb_cv\": {\"width\": 1441, \"height\": 1080, \"fps\": 30, \"bitrate_bps\": 0, "
              "\"keyframe_interval_frames\": 0, \"live_frame_interval_frames\": 0}"));
  EXPECT_EQ(oddW.first, ML2REC_ERR_INVALID_ARG);
  EXPECT_EQ(oddW.second, "streams.rgb_cv.width: must be even");

  const auto oddH = configure(
      streams("\"rgb_mr\": {\"width\": 1440, \"height\": 1081, \"fps\": 30, \"bitrate_bps\": 0, "
              "\"keyframe_interval_frames\": 0, \"capture_mode\": \"mixed_reality\"}"));
  EXPECT_EQ(oddH.first, ML2REC_ERR_INVALID_ARG);
  EXPECT_EQ(oddH.second, "streams.rgb_mr.height: must be even");
}

TEST(Config, AutoBitrateCapsAtFortyMegabitsPerSecond) {
  const auto readVideo = [](const char* json) {
    rapidjson::Document d;
    d.Parse(json);
    ml2rec::ConfigPart part(d, "streams.rgb_cv");
    const ml2rec::VideoConfig cfg = ml2rec::VideoConfig::read(ml2rec::VideoKind::kRgbCv, part);
    part.finish();
    return cfg;
  };
  const ml2rec::VideoConfig high = readVideo(
      "{\"width\": 4096, \"height\": 4096, \"fps\": 60, \"bitrate_bps\": 0, "
      "\"keyframe_interval_frames\": 0, \"live_frame_interval_frames\": 0}");
  EXPECT_EQ(high.bitrateBps, 40000000u);

  const ml2rec::VideoConfig base = readVideo(
      "{\"width\": 1440, \"height\": 1080, \"fps\": 30, \"bitrate_bps\": 0, "
      "\"keyframe_interval_frames\": 0, \"live_frame_interval_frames\": 0}");
  EXPECT_EQ(base.bitrateBps, 10000000u);

  const ml2rec::VideoConfig explicitHigh = readVideo(
      "{\"width\": 4096, \"height\": 2160, \"fps\": 60, \"bitrate_bps\": 60000000, "
      "\"keyframe_interval_frames\": 0, \"live_frame_interval_frames\": 0}");
  EXPECT_EQ(explicitHigh.bitrateBps, 60000000u);
}
