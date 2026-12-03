"""The timecode part of the frame-accuracy test, on synthetic readings and markers."""

import sys
from pathlib import Path

import numpy as np
import pytest

cv2 = pytest.importorskip("cv2")  # the device tools need OpenCV; the package does not
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/device"))
from frame_accuracy_check import (  # noqa: E402
    counts,
    find_recording,
    fit_timecode,
    read_markers,
    timecode_passes,
)
from timecode_page import DICTIONARY, PERIOD, marker_ids  # noqa: E402

RNG = np.random.default_rng(3)


def page(n: int) -> np.ndarray:
    """The two markers of count n, side by side on white, as RGB."""
    d = cv2.aruco.getPredefinedDictionary(DICTIONARY)
    img = np.full((240, 480), 255, np.uint8)
    for k, marker in enumerate(marker_ids(n)):
        img[40:200, 40 + 240 * k : 200 + 240 * k] = cv2.aruco.generateImageMarker(d, marker, 160)
    return cv2.cvtColor(img, cv2.COLOR_GRAY2RGB)


def readings(t_s: np.ndarray, offset: float) -> list[list[float]]:
    return [[(60.0 * t + offset) % PERIOD] for t in t_s]


def test_reads_both_markers_of_a_count():
    ids = read_markers(page(21))
    assert ids == sorted(marker_ids(21))
    assert counts(ids) == [21.5]


def test_one_marker_gives_the_moment_it_changed():
    even, _ = marker_ids(20)
    assert counts([even]) == [21.0]


def test_a_clean_timecode_passes():
    t_s = np.arange(300) / 30 + RNG.normal(0, 0.002, 300)
    fit = fit_timecode(readings(t_s, 997.3), t_s)  # wraps past PERIOD
    assert fit["misread"] == 0
    assert fit["worst_ms"] < 10
    assert abs(fit["rate_hz"] - 60) < 0.1
    assert timecode_passes(fit)


def test_misread_markers_are_counted():
    t_s = np.arange(300) / 30
    r = readings(t_s, 5.0)
    for i in range(0, 300, 25):
        r[i] = [float(RNG.integers(0, PERIOD))]
    fit = fit_timecode(r, t_s)
    assert fit["misread"] >= 10
    assert timecode_passes(fit)


def test_frames_one_frame_late_fail():
    t_s = np.arange(300) / 30
    late = np.where(np.arange(300) >= 150, 1 / 30, 0.0)
    fit = fit_timecode(readings(t_s - late, 5.0), t_s)
    assert fit["step_ms"] > 30
    assert not timecode_passes(fit)


def test_finds_the_recording_of_a_run(tmp_path):
    (tmp_path / "recording.vrs").touch()
    assert find_recording(tmp_path) == tmp_path / "recording.vrs"


def test_finds_the_recording_in_a_session_folder(tmp_path):
    session = tmp_path / "20260102T030405Z_app_test"
    session.mkdir()
    (session / "recording.vrs").touch()
    (tmp_path / "raw_rgb_cv").mkdir()
    assert find_recording(tmp_path) == session / "recording.vrs"


def test_says_when_there_is_no_recording(tmp_path):
    with pytest.raises(SystemExit):
        find_recording(tmp_path)
