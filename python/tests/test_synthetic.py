"""The S1 gate: a file written by the native core reads correctly in every tool."""

import numpy as np
import pytest

from ml2rec.check import check
from ml2rec.reader import Recording
from ml2rec.testing import read_code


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


def test_gaze_has_aria_and_ml2_fields(synthetic):
    g = Recording(synthetic).table("eye_gaze")
    assert len(g["tracker_timestamp_ns"]) > 100
    d = g["gaze_direction_combined_in_device_normalized_xyz"]
    np.testing.assert_allclose(np.linalg.norm(d, axis=1), 1.0, atol=1e-5)
    assert np.all(g["left_eye/pupil_diameter_meter"] == pytest.approx(0.004))
    assert np.all(g["left_eye_ml2/confidence"] == 2)
    # The fake tracker samples 20 ms before the display time the poses were queried at.
    lag = g["poses_query_timestamp_ns"] - g["tracker_timestamp_ns"]
    np.testing.assert_allclose(lag, 20e6, atol=1e3)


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


def test_projectaria_tools_decodes_rgb_by_type(synthetic, tmp_path):
    """projectaria_tools refuses files with a gaze stream but no Aria calibration (M0 finding),
    so this checks RGB on its own through a gaze-free copy written the same way."""
    pytest.importorskip("projectaria_tools")
    import os
    import subprocess

    from conftest import WRITER
    from projectaria_tools.core import data_provider
    from projectaria_tools.core.stream_id import StreamId

    from ml2rec.testing import write_packets

    write_packets(tmp_path / "cv.bin", 60)
    out = tmp_path / "nogaze.vrs"
    env = dict(os.environ, ML2REC_SYNTH_NO_GAZE="1")
    subprocess.run(
        [WRITER, out, tmp_path / "cv.bin", "30"], check=True, env=env, capture_output=True
    )
    provider = data_provider.create_vrs_data_provider(str(out))
    sid = StreamId("214-1")
    assert provider.get_num_data(sid) == 60
    for i in [0, 29, 31, 59]:
        image, record = provider.get_image_data_by_index(sid, i)
        assert read_code(image.to_numpy_array()) == record.frame_number == i


def test_health_check_passes(synthetic):
    result = check(synthetic)
    by_label = {r.label: r for r in result.streams}
    assert by_label["rgb_cv"].status == "PASS", by_label["rgb_cv"].messages
    assert by_label["eye_gaze"].gap_drops == 0
    assert result.status in ("PASS", "WARN")
