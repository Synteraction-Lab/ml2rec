// `world`, the core's own OpenXR space, against the fake runtime: what it is, its changes, the app
// space's link to it, and the poses recorded in it.
#include <gtest/gtest.h>

#include <cmath>
#include <string>
#include <vector>

#include <vrs/DataLayout.h>

#include "xr_recording.h"

namespace {

using ml2rec::Pose;

struct WorldRecord {
  int64_t tNs = 0;
  int kind = -1;
  std::string type;
  int64_t changeTNs = 0, changeXrTime = 0;
  Pose newFromOld, worldFromApp;
};

Pose pose(const vrs::Point3Df& t, const vrs::Point4Df& q) {
  return {{t.x(), t.y(), t.z()}, {q.x(), q.y(), q.z(), q.w()}};
}

struct WorldRecords : vrs::RecordFormatStreamPlayer {
  std::vector<WorldRecord> records;
  bool onDataLayoutRead(const vrs::CurrentRecord& r, size_t, vrs::DataLayout& dl) override {
    if (r.recordType != vrs::Record::Type::DATA) return true;
    WorldRecord w;
    w.tNs = dl.findDataPieceValue<int64_t>("capture_timestamp_ns")->get();
    w.kind = dl.findDataPieceValue<uint8_t>("kind")->get();
    w.type = dl.findDataPieceString("world_space_type")->get();
    w.changeTNs = dl.findDataPieceValue<int64_t>("change_timestamp_ns")->get();
    w.changeXrTime = dl.findDataPieceValue<int64_t>("change_xr_time_ns")->get();
    w.newFromOld = pose(dl.findDataPieceValue<vrs::Point3Df>("T_newworld_oldworld_txyz_m")->get(),
                        dl.findDataPieceValue<vrs::Point4Df>("T_newworld_oldworld_qxyzw")->get());
    w.worldFromApp = pose(dl.findDataPieceValue<vrs::Point3Df>("T_world_app_txyz_m")->get(),
                          dl.findDataPieceValue<vrs::Point4Df>("T_world_app_qxyzw")->get());
    records.push_back(w);
    return true;
  }
  std::vector<WorldRecord> of(int kind) const {
    std::vector<WorldRecord> out;
    for (const WorldRecord& w : records) {
      if (w.kind == kind) out.push_back(w);
    }
    return out;
  }
};

struct HeadPoses : vrs::RecordFormatStreamPlayer {
  std::vector<int64_t> xrTimes;
  std::vector<Pose> poses;
  bool onDataLayoutRead(const vrs::CurrentRecord& r, size_t, vrs::DataLayout& dl) override {
    if (r.recordType != vrs::Record::Type::DATA) return true;
    xrTimes.push_back(dl.findDataPieceValue<int64_t>("xr_time_ns")->get());
    poses.push_back(pose(dl.findDataPieceValue<vrs::Point3Df>("T_world_head_txyz_m")->get(),
                         dl.findDataPieceValue<vrs::Point4Df>("T_world_head_qxyzw")->get()));
    return true;
  }
};

struct Gaze : vrs::RecordFormatStreamPlayer {
  std::vector<bool> valid;
  std::vector<vrs::Point3Df> origins, directions;
  std::vector<int64_t> xrTimes;
  bool onDataLayoutRead(const vrs::CurrentRecord& r, size_t, vrs::DataLayout& dl) override {
    if (r.recordType != vrs::Record::Type::DATA) return true;
    valid.push_back(dl.findDataPieceValue<vrs::Bool>("gaze_in_world_valid")->get());
    origins.push_back(dl.findDataPieceValue<vrs::Point3Df>("gaze_origin_in_world_m")->get());
    directions.push_back(dl.findDataPieceValue<vrs::Point3Df>("gaze_direction_in_world")->get());
    xrTimes.push_back(dl.findDataPieceValue<int64_t>("tracker_xr_time_ns")->get());
    return true;
  }
};

struct Rendered : vrs::RecordFormatStreamPlayer {
  std::vector<bool> inWorld;
  std::vector<Pose> left;
  bool onDataLayoutRead(const vrs::CurrentRecord& r, size_t, vrs::DataLayout& dl) override {
    if (r.recordType != vrs::Record::Type::DATA) return true;
    inWorld.push_back(dl.findDataPieceValue<vrs::Bool>("in_world")->get());
    left.push_back(pose(dl.findDataPieceValue<vrs::Point3Df>("T_world_leftview_txyz_m")->get(),
                        dl.findDataPieceValue<vrs::Point4Df>("T_world_leftview_qxyzw")->get()));
    return true;
  }
};

void expectNear(const ml2rec::Vec3f& a, const ml2rec::Vec3f& b, const std::string& what) {
  EXPECT_NEAR(a.x, b.x, 1e-5) << what;
  EXPECT_NEAR(a.y, b.y, 1e-5) << what;
  EXPECT_NEAR(a.z, b.z, 1e-5) << what;
}
// The same rotation: q and -q are.
void expectNear(const Pose& a, const Pose& b, const std::string& what) {
  expectNear(a.position, b.position, what);
  const float sign = a.orientation.w * b.orientation.w < 0 ? -1.0f : 1.0f;
  EXPECT_NEAR(a.orientation.x, sign * b.orientation.x, 1e-5) << what;
  EXPECT_NEAR(a.orientation.y, sign * b.orientation.y, 1e-5) << what;
  EXPECT_NEAR(a.orientation.z, sign * b.orientation.z, 1e-5) << what;
  EXPECT_NEAR(a.orientation.w, sign * b.orientation.w, 1e-5) << what;
}

Pose yawed(float rad, ml2rec::Vec3f at) {
  const XrQuaternionf q = fake_xr::yaw(rad);
  return {at, {q.x, q.y, q.z, q.w}};
}
const Pose kAppInWorld = yawed(0.6f, {1.0f, -0.2f, 0.5f});
// A recentre: the new origin, in the old world.
const Pose kRecentre = yawed(-0.4f, {0.3f, 0, -2.0f});

class WorldSpace : public XrRecording {
 protected:
  void SetUp() override {
    fake_xr::install();
    fake_xr::setAppInWorld(kAppInWorld);
    fake_xr::setHandles(fake_xr::kSession, 0x5);  // a new app space, with that link
  }
  void TearDown() override {
    XrRecording::TearDown();
    fake_xr::gUnboundedUnsupported = false;
    fake_xr::gAppNotLocated = false;
    fake_xr::setAppInWorld({});
    fake_xr::setHandles(fake_xr::kSession);
  }
  // XrRecording::start() installs the runtime again, which keeps the app space and its link.
  void start(uint32_t streams = 0) {
    create(test_config::Config().xr(streams | test_config::kWorldSpace));
    fake_xr::setHandles(fake_xr::kSession, 0x5);
    ASSERT_EQ(ml2rec_session_start(s_, path_.c_str()), ML2REC_OK);
    clock_.waitForSleepers(2);
  }
  WorldRecords stopAndRead() {
    stop();
    return read<WorldRecords>("world_space");
  }
  XrReferenceSpaceType worldType() const {
    return static_cast<XrReferenceSpaceType>(fake_xr::gWorldType.load());
  }
};

TEST_F(WorldSpace, SaysWhatWorldIsAndWhereTheAppSpaceLies) {
  const int64_t started = ml2rec_clock_monotonic_ns();
  start();
  clock_.advanceMs(500);
  const WorldRecords w = stopAndRead();
  ASSERT_EQ(w.records.size(), 2u);
  EXPECT_EQ(w.records[0].kind, 0);
  EXPECT_EQ(w.records[0].type, "UNBOUNDED");
  EXPECT_EQ(w.records[1].kind, 2);
  EXPECT_EQ(w.records[1].type, "UNBOUNDED");
  EXPECT_GE(w.records[1].tNs, started);
  expectNear(w.records[1].worldFromApp, kAppInWorld, "T_world_app");
  EXPECT_TRUE(std::isnan(w.records[1].newFromOld.position.x));
  EXPECT_TRUE(std::isnan(w.records[0].worldFromApp.position.x));
}

TEST_F(WorldSpace, IsLocalWhenTheRuntimeOffersNoUnbounded) {
  fake_xr::gUnboundedUnsupported = true;
  fake_xr::setHandles(0x2c, 0x5);  // a new session makes its spaces again
  fake_xr::setHandles(fake_xr::kSession, 0x5);
  ASSERT_EQ(worldType(), XR_REFERENCE_SPACE_TYPE_LOCAL);
  start();
  clock_.advanceMs(100);
  const WorldRecords w = stopAndRead();
  ASSERT_FALSE(w.records.empty());
  EXPECT_EQ(w.records[0].type, "LOCAL");
  fake_xr::gUnboundedUnsupported = false;
  fake_xr::setHandles(0x2c, 0x5);
}

TEST_F(WorldSpace, RecordsARecentreWithTheOldWorldInTheNew) {
  start();
  clock_.advanceMs(100);
  const int64_t polled = ml2rec_clock_monotonic_ns();
  fake_xr::changeSpace(worldType(), kRecentre);
  clock_.advanceMs(100);
  const WorldRecords w = stopAndRead();
  const std::vector<WorldRecord> changes = w.of(1), links = w.of(2);
  ASSERT_EQ(changes.size(), 1u);
  EXPECT_EQ(changes[0].tNs, polled);
  EXPECT_EQ(changes[0].type, "UNBOUNDED");
  EXPECT_EQ(changes[0].changeXrTime, polled + fake_xr::gXrOffsetNs);
  EXPECT_EQ(changes[0].changeTNs, polled);
  expectNear(changes[0].newFromOld, ml2rec::inverse(kRecentre), "T_newworld_oldworld");
  ASSERT_EQ(links.size(), 2u);
  EXPECT_GE(links[1].tNs, polled);
  expectNear(links[1].worldFromApp, ml2rec::compose(ml2rec::inverse(kRecentre), kAppInWorld),
             "T_world_app after");
}

TEST_F(WorldSpace, RecordsAChangeWithoutItsLink) {
  start();
  clock_.advanceMs(100);
  fake_xr::changeSpace(worldType(), kRecentre, false);
  clock_.advanceMs(100);
  const std::vector<WorldRecord> changes = stopAndRead().of(1);
  ASSERT_EQ(changes.size(), 1u);
  EXPECT_TRUE(std::isnan(changes[0].newFromOld.position.x));
  EXPECT_TRUE(std::isnan(changes[0].newFromOld.orientation.w));
}

// A change of the app's space, or another app space, moves the link but not `world`.
TEST_F(WorldSpace, RecordsTheAppSpaceAtEachChange) {
  start();
  clock_.advanceMs(100);
  const Pose moved = yawed(-1.0f, {0, 0, 3});
  fake_xr::setAppInWorld(moved);
  fake_xr::setHandles(fake_xr::kSession, 0x6);
  clock_.advanceMs(100);
  fake_xr::changeSpace(XR_REFERENCE_SPACE_TYPE_LOCAL, kRecentre);
  clock_.advanceMs(100);
  fake_xr::changeSpace(XR_REFERENCE_SPACE_TYPE_STAGE, kRecentre, true, 0x99);  // another session's
  clock_.advanceMs(100);
  const WorldRecords w = stopAndRead();
  EXPECT_TRUE(w.of(1).empty());
  const std::vector<WorldRecord> links = w.of(2);
  ASSERT_EQ(links.size(), 3u);
  expectNear(links[0].worldFromApp, kAppInWorld, "at the start");
  expectNear(links[1].worldFromApp, moved, "another app space");
  expectNear(links[2].worldFromApp, ml2rec::compose(moved, kRecentre), "the app space's change");
}

TEST_F(WorldSpace, RecordsWorldAgainForANewSession) {
  start();
  clock_.advanceMs(100);
  fake_xr::setHandles(0x2d, 0x5);
  clock_.advanceMs(100);
  const WorldRecords w = stopAndRead();
  fake_xr::setHandles(fake_xr::kSession, 0x5);
  const std::vector<WorldRecord> worlds = w.of(0);
  ASSERT_EQ(worlds.size(), 2u);
  EXPECT_GT(worlds[1].tNs, worlds[0].tNs);
  EXPECT_EQ(w.of(2).size(), 2u);
}

// Until the runtime can locate the app space, nothing is said of it, and it is asked rarely.
TEST_F(WorldSpace, WaitsForTheAppSpaceToBeLocated) {
  fake_xr::gAppNotLocated = true;
  fake_xr::setHandles(fake_xr::kSession, 0x7);
  const int before = fake_xr::gAppLocateCalls;
  start(test_config::kEyeGaze);  // which wants it for every sample
  clock_.advanceMs(1000);
  EXPECT_LE(fake_xr::gAppLocateCalls - before, 25);
  fake_xr::gAppNotLocated = false;
  clock_.advanceMs(200);
  const std::vector<WorldRecord> links = stopAndRead().of(2);
  ASSERT_EQ(links.size(), 1u);
  expectNear(links[0].worldFromApp, kAppInWorld, "T_world_app");
}

// A head pose located while `world` changes is not taken for one in the old `world`.
TEST_F(WorldSpace, AHeadPoseLocatedDuringAChangeIsUnknown) {
  ml2rec::XrReader& xr = ml2rec::XrReader::get();
  const uint64_t epoch = xr.spaceEpoch();
  Pose head;
  EXPECT_EQ(xr.headPoseAt(ml2rec_clock_monotonic_ns(), epoch, &head),
            ml2rec::XrReader::HeadLookup::kTracked);
  fake_xr::gChangeWorldWhileLocating = true;
  EXPECT_EQ(xr.headPoseAt(ml2rec_clock_monotonic_ns(), epoch, &head),
            ml2rec::XrReader::HeadLookup::kSpaceChanged);
  EXPECT_FALSE(fake_xr::gChangeWorldWhileLocating);
  EXPECT_TRUE(std::isnan(head.position.x));
}

// A recentre announced ahead of its time: the link located before then would be the old one.
TEST_F(WorldSpace, NoLinkIsTakenBeforeAChangeHolds) {
  start();
  clock_.advanceMs(100);
  fake_xr::changeSpace(worldType(), kRecentre, true, fake_xr::kSession, 70000000);
  ml2rec::XrReader& xr = ml2rec::XrReader::get();
  ml2rec::XrAppLink link;
  EXPECT_FALSE(xr.appInWorld(&link));
  clock_.advanceMs(20);
  EXPECT_FALSE(xr.appInWorld(&link));
  clock_.advanceMs(100);
  ASSERT_TRUE(xr.appInWorld(&link));
  const Pose after = ml2rec::compose(ml2rec::inverse(kRecentre), kAppInWorld);
  expectNear(link.worldFromApp, after, "T_world_app after");
  const std::vector<WorldRecord> links = stopAndRead().of(2);
  ASSERT_EQ(links.size(), 3u);
  expectNear(links[0].worldFromApp, kAppInWorld, "at the start");
  EXPECT_TRUE(std::isnan(links[1].worldFromApp.position.x));  // polled before the change holds
  expectNear(links[2].worldFromApp, after, "once it holds");
}

// Another app space that cannot be located yet ends the link before it.
TEST_F(WorldSpace, AnAppSpaceNotLocatedYetEndsTheLinkBefore) {
  start();
  clock_.advanceMs(100);
  fake_xr::gAppNotLocated = true;
  fake_xr::setHandles(fake_xr::kSession, 0x6);
  clock_.advanceMs(200);
  fake_xr::gAppNotLocated = false;
  clock_.advanceMs(200);
  const std::vector<WorldRecord> links = stopAndRead().of(2);
  ASSERT_EQ(links.size(), 3u);
  expectNear(links[0].worldFromApp, kAppInWorld, "at the start");
  EXPECT_TRUE(std::isnan(links[1].worldFromApp.position.x));
  expectNear(links[2].worldFromApp, kAppInWorld, "once located");
}

// Nor is a link found while a space changes.
TEST_F(WorldSpace, ALinkFoundDuringAChangeIsLookedUpAgain) {
  ml2rec::XrReader& xr = ml2rec::XrReader::get();
  fake_xr::setHandles(fake_xr::kSession, 0x8);
  fake_xr::gChangeWorldWhileLocating = true;
  ml2rec::XrAppLink link;
  EXPECT_FALSE(xr.appInWorld(&link));
  ASSERT_TRUE(xr.appInWorld(&link));
  EXPECT_EQ(link.version, xr.appLinkVersion());
  expectNear(link.worldFromApp, fake_xr::appInWorld(), "T_world_app");
}

// What C# converts Unity's positions with.
TEST_F(WorldSpace, TheAppGetsTheLink) {
  float t[3], q[4];
  ASSERT_EQ(ml2rec_xr_world_from_app(t, q), ML2REC_OK);
  expectNear({{t[0], t[1], t[2]}, {q[0], q[1], q[2], q[3]}}, kAppInWorld, "T_world_app");
  fake_xr::gAppNotLocated = true;
  fake_xr::setHandles(fake_xr::kSession, 0x9);
  EXPECT_EQ(ml2rec_xr_world_from_app(t, q), ML2REC_ERR_STATE);
  EXPECT_EQ(ml2rec_xr_world_from_app(nullptr, q), ML2REC_ERR_INVALID_ARG);
}

TEST_F(WorldSpace, TheHeadPoseIsInWorld) {
  start(test_config::kHeadPose);
  clock_.advanceMs(500);
  stop();
  const HeadPoses h = read<HeadPoses>("head_pose");
  ASSERT_GT(h.poses.size(), 10u);
  for (size_t i = 0; i < h.poses.size(); ++i) {
    const Pose inApp = yawed(fake_xr::headYaw(h.xrTimes[i]), {0, 1.6f, 0});
    expectNear(h.poses[i], ml2rec::compose(kAppInWorld, inApp), "head " + std::to_string(i));
  }
}

// The gaze is in `world`, recorded and live alike, so the app's numbers are the recording's.
TEST_F(WorldSpace, TheGazeIsInWorldRecordedAndLive) {
  start(test_config::kEyeGaze);
  clock_.advanceMs(500);
  ml2rec_gaze_sample live{};
  ASSERT_EQ(ml2rec_session_latest_gaze(s_, &live), ML2REC_OK);
  ASSERT_TRUE(live.flags & ML2REC_GAZE_IN_WORLD_VALID);
  const Pose liveInWorld = ml2rec::compose(
      kAppInWorld, yawed(fake_xr::gazeYaw(live.t_ns + fake_xr::gXrOffsetNs), {0, 0, 0}));
  const ml2rec::Vec3f liveOrigin{live.origin_in_world_m[0], live.origin_in_world_m[1],
                                 live.origin_in_world_m[2]};
  const ml2rec::Vec3f liveDirection{live.direction_in_world[0], live.direction_in_world[1],
                                    live.direction_in_world[2]};
  expectNear(liveOrigin, liveInWorld.position, "live origin");
  expectNear(liveDirection, ml2rec::forward(liveInWorld.orientation), "live direction");
  stop();
  const Gaze g = read<Gaze>("eye_gaze");
  ASSERT_GT(g.valid.size(), 10u);
  for (size_t i = 0; i < g.valid.size(); ++i) {
    ASSERT_TRUE(g.valid[i]);
    const Pose inWorld =
        ml2rec::compose(kAppInWorld, yawed(fake_xr::gazeYaw(g.xrTimes[i]), {0, 0, 0}));
    const vrs::Point3Df& o = g.origins[i];
    const vrs::Point3Df& d = g.directions[i];
    expectNear({o.x(), o.y(), o.z()}, inWorld.position, "origin");
    expectNear({d.x(), d.y(), d.z()}, ml2rec::forward(inWorld.orientation), "direction");
  }
}

TEST_F(WorldSpace, TheRenderedViewsAreInWorld) {
  start(test_config::kRenderedPose);
  clock_.advanceMs(20);
  const int64_t display = ml2rec_clock_monotonic_ns() + 30000000;
  fake_xr::endFrame(display, 0x5);
  clock_.advanceMs(20);
  fake_xr::endFrame(display + 16000000, 0x5);
  fake_xr::setHandles(fake_xr::kSession, 0x6);  // before it is written
  clock_.advanceMs(20);
  stop();
  const Rendered r = read<Rendered>("rendered_pose");
  ASSERT_EQ(r.inWorld.size(), 2u);
  EXPECT_TRUE(r.inWorld[0]);
  const Pose view = yawed(fake_xr::headYaw(display + fake_xr::gXrOffsetNs),
                          {-fake_xr::kHalfEyeDistanceM, 1.6f, 0});
  expectNear(r.left[0], ml2rec::compose(kAppInWorld, view), "left view");
  EXPECT_FALSE(r.inWorld[1]) << "rendered in a space that was replaced since";
}

// A space change announced for a future changeTime bumps appLinkVersion immediately. A frame
// submitted before changeTime and drained after changeTime must not be composed with the new link.
TEST_F(WorldSpace, FutureSpaceChangeDoesNotMisbindEarlierRenderedFrameOnDelayedDrain) {
  start(test_config::kRenderedPose);
  clock_.advanceMs(20);
  const int64_t now = ml2rec_clock_monotonic_ns();
  const Pose newAppInWorld = yawed(-0.8f, {-3.0f, 0.5f, 2.0f});
  // Runtime announces a recentre taking effect 200 ms from now.
  fake_xr::changeSpace(XR_REFERENCE_SPACE_TYPE_UNBOUNDED_MSFT, kRecentre, true, fake_xr::kSession,
                       200000000);
  fake_xr::setAppInWorld(newAppInWorld);

  // Frame 0 is rendered for displayTime = now + 50 ms (strictly before the 200 ms changeTime)
  // and sits queued without draining until after changeTime passes.
  const int64_t preChangeDisplay = now + 50000000;
  fake_xr::endFrame(preChangeDisplay, 0x5);

  // Jump past changeTime in one step so Frame 0 is drained only after the new link is locatable.
  clock_.advanceMs(250);
  const int64_t postChangeDisplay = ml2rec_clock_monotonic_ns() + 20000000;
  fake_xr::endFrame(postChangeDisplay, 0x5);
  clock_.advanceMs(20);
  stop();

  const Rendered r = read<Rendered>("rendered_pose");
  ASSERT_EQ(r.inWorld.size(), 2u);
  EXPECT_FALSE(r.inWorld[0]) << "pre-change frame must not be bound to post-change world link";
  EXPECT_TRUE(r.inWorld[1]) << "post-change frame must use the new world link";
  const Pose postView = yawed(fake_xr::headYaw(postChangeDisplay + fake_xr::gXrOffsetNs),
                              {-fake_xr::kHalfEyeDistanceM, 1.6f, 0});
  expectNear(r.left[1], ml2rec::compose(newAppInWorld, postView), "post-change left view");
}

}  // namespace
