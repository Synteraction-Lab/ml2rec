"""A file written by the native core reads correctly."""

import numpy as np
import pytest
from synthetic_clips import read_code

from ml2rec.check import check
from ml2rec.reader import Recording


def test_streams_and_tags(synthetic):
    rec = Recording(synthetic)
    assert rec.file_tags["device_type"] == "MagicLeap2"
    labels = {s.label for s in rec.streams}
    assert {
        "eye_gaze",
        "gaze_behavior",
        "head_pose",
        "rgb_cv",
        "rgb_mr",
        "unity_frame",
        "time_BOOTTIME",
        "time_REALTIME",
        "time_XR_TIME",
        "stats",
    } <= labels
    assert rec.stream("rgb_cv").stream_id == "214-1"
    assert rec.stream("eye_gaze").stream_id == "373-1"


def test_eye_size_limits_are_in_the_configuration(synthetic):
    config = Recording(synthetic).configuration("eye_gaze")
    assert config["eye_width_max"] == pytest.approx(0.03)
    assert config["eye_height_max"] == pytest.approx(0.02)


def test_gaze_fields(synthetic):
    g = Recording(synthetic).table("eye_gaze")
    assert len(g["tracker_timestamp_ns"]) > 100
    d = g["gaze_direction_in_head"]
    np.testing.assert_allclose(np.linalg.norm(d, axis=1), 1.0, atol=1e-5)
    assert np.all(g["left/pupil_diameter"] == pytest.approx(0.004))
    assert np.all(g["left/confidence"] == 2)
    np.testing.assert_allclose(g["left/origin_in_head_m"][:, 0], -0.032, atol=1e-6)
    np.testing.assert_allclose(g["fixation_point_in_head_m"][:, 2], -1.0, atol=1e-6)
    # The fake tracker's samples become available 50 ms after they are taken, and the core polls
    # every 2 ms. The tracker reports a sample's time with a microsecond of jitter.
    lag = g["query_timestamp_ns"] - g["tracker_timestamp_ns"]
    assert lag.min() >= 50e6 - 1000
    assert lag.max() <= 52e6
    # Every sample once: no repeats, no skips.
    dt = np.diff(g["tracker_timestamp_ns"])
    np.testing.assert_allclose(dt, 1e9 / 60, atol=1100)


def test_the_index_counts_every_record(synthetic):
    rec = Recording(synthetic)
    for s in rec.streams:
        assert rec.count(s.label) == len(rec.table(s.label)["record_timestamp_s"]) > 0


def test_xr_time_pairs_convert_back(synthetic):
    rec = Recording(synthetic)
    g = rec.table("eye_gaze")
    mono = rec.to_monotonic("XR_TIME", g["tracker_xr_time_ns"])
    np.testing.assert_allclose(mono, g["tracker_timestamp_ns"], atol=1e4)


@pytest.mark.parametrize("label", ["rgb_cv", "rgb_mr"])
def test_video_random_access_matches_sequential(synthetic, label):
    video = Recording(synthetic).video(label)
    assert len(video) == 90
    for i in [0, 1, 14, 15, 29, 30, 31, 89, 45, 2]:
        assert read_code(video.frame(i)) == i
    keys = video.table["image_key_frame_index"]
    assert keys[0] == 0
    assert np.all(np.diff(video.timestamps_ns) > 0)


def test_head_pose_follows_the_fake_head(synthetic):
    h = Recording(synthetic).table("head_pose")
    np.testing.assert_allclose(h["T_world_head_txyz_m"][:, 1], 1.6, atol=1e-6)
    np.testing.assert_allclose(np.linalg.norm(h["T_world_head_qxyzw"], axis=1), 1.0, atol=1e-5)
    np.testing.assert_allclose(np.diff(h["capture_timestamp_ns"]), 1e9 / 60, atol=1)
    # Asked for 100 ms after its time, so it is no prediction; the last ones at the stop.
    query = h["query_timestamp_ns"]
    age = query - h["capture_timestamp_ns"]
    assert age[query < query.max()].min() >= 100e6
    assert age.min() >= 0
    assert age.max() < 112e6


def test_rendered_pose_is_what_the_app_submitted(synthetic):
    r = Recording(synthetic).table("rendered_pose")
    assert len(r["capture_timestamp_ns"]) > 170
    assert np.all(r["in_app_space"])
    assert np.all(r["view_count"] == 2)
    np.testing.assert_allclose(r["T_world_leftview_txyz_m"][:, 0], -0.032, atol=1e-6)
    ahead = r["capture_timestamp_ns"] - r["submit_timestamp_ns"]
    np.testing.assert_allclose(ahead, 30e6, atol=1)


def test_health_check_passes(synthetic):
    result = check(synthetic)
    by_label = {r.label: r for r in result.streams}
    assert by_label["rgb_cv"].status == "PASS", by_label["rgb_cv"].messages
    assert by_label["eye_gaze"].gap_drops == 0
    assert result.status in ("PASS", "WARN")
