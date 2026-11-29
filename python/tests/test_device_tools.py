"""The device test scripts' own logic, which no headset run can check."""

import importlib.util
import sys
from pathlib import Path

import numpy as np
import pytest

TOOLS = Path(__file__).resolve().parents[2] / "tools" / "device"


def load(name):
    spec = importlib.util.spec_from_file_location(name, TOOLS / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


@pytest.fixture(scope="module")
def fit():
    pytest.importorskip("cv2")
    return load("frame_accuracy").fit_timecode


def test_a_twin_without_readable_markers_does_not_match():
    pytest.importorskip("cv2")
    same_frame = load("frame_accuracy").same_frame
    picture = np.full((480, 640, 3), 128, np.uint8)
    assert not same_frame(picture, picture)


def clean(n=300, rate=60.0):
    t = np.arange(n) / 30
    return np.floor(rate * t + 1234.3), t


def test_exact_timing_is_within_one_display_frame(fit):
    f = fit(*clean())
    assert f["misread"] == 0
    assert f["worst_ms"] <= 1000 / 60
    assert f["step_ms"] < 5
    assert f["rate_hz"] == pytest.approx(60, abs=0.02)


def test_misread_markers_are_counted_and_do_not_move_the_line(fit):
    codes, t = clean()
    rng = np.random.default_rng(1)
    bad = rng.choice(len(codes), 12, replace=False)
    codes[bad] = rng.integers(0, 999_999, 12)
    f = fit(codes, t)
    assert f["misread"] == 12
    assert f["worst_ms"] <= 1000 / 60


@pytest.mark.parametrize("ms", [34, 50, 80])
def test_a_block_of_mistimed_frames_is_not_called_misread(fit, ms):
    codes, t = clean()
    codes[150:] += round(ms * 60 / 1000)  # as if every later frame carried the wrong time
    assert fit(codes, t)["step_ms"] > load("frame_accuracy").STEP_LIMIT_MS


@pytest.mark.parametrize("ms", [200, 1000])
def test_a_large_jump_exceeds_the_misread_limit(fit, ms):
    codes, t = clean()
    codes[150:] += round(ms * 60 / 1000)
    f = fit(codes, t)
    limit = load("frame_accuracy").MISREAD_LIMIT
    assert f["worst_ms"] > 1000 / 60 or f["misread"] / len(codes) > limit


def test_a_wrong_clock_rate_shows_in_the_rate(fit):
    f = fit(*clean(rate=60.6))
    assert f["rate_hz"] == pytest.approx(60.6, abs=0.02)


def test_one_shifted_frame_fails(fit):
    codes, t = clean()
    codes[100] += 3  # 50 ms: too small to be a misread marker, too large for one display frame
    assert fit(codes, t)["worst_ms"] > 1000 / 60


def test_metrics_survive_adb_stalls():
    metrics = load("metrics")

    class Stalls:
        def run(self, *a, **k):
            raise metrics.subprocess.TimeoutExpired("adb", 10)

        TimeoutExpired = metrics.subprocess.TimeoutExpired

    real = metrics.subprocess
    metrics.subprocess = Stalls()
    try:
        assert metrics.adb("anything") == ""
    finally:
        metrics.subprocess = real
    assert metrics.cpu_times("") == {}
    assert metrics.service_memory("VmRSS:\t   16480 kB\nMemAvailable:    5623564 kB\n") == {
        "sensor_service_rss_kb": 16480,
        "mem_available_kb": 5623564,
    }
    assert metrics.service_memory("") == {}
