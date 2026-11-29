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
    f = load("frame_accuracy").fit_timecode
    return lambda codes, t: f([[c % 1000] for c in codes], t)


def noise(seed):
    return np.random.default_rng(seed).integers(0, 255, (90, 120, 3), np.uint8)


def test_a_twin_matches_its_own_frame_only():
    pytest.importorskip("cv2")
    same_frame = load("frame_accuracy").same_frame
    before, own, after = noise(1), noise(2), noise(3)
    twin = np.clip(own.astype(int) + 2, 0, 255).astype(np.uint8)
    assert same_frame(own, twin, [before, after])
    assert not same_frame(before, twin, [own])  # the frame before it
    assert not same_frame(own, noise(4), [before, after])
    assert not same_frame(own, twin, [own])  # a still scene cannot tell them apart


def page(n):
    """What the timecode page shows at count n."""
    import cv2

    tool = load("timecode_page")
    d = cv2.aruco.getPredefinedDictionary(tool.DICTIONARY)
    img = np.full((240, 480), 255, np.uint8)
    for x, marker in zip((30, 270), tool.marker_ids(n), strict=True):
        img[30:210, x : x + 180] = cv2.aruco.generateImageMarker(d, marker, 180)
    return img.astype(float)


def exposure(middle_s, length_s):
    """A picture of the page, blended over the exposure like the camera does."""
    start, end = (middle_s - length_s / 2) * 60, (middle_s + length_s / 2) * 60
    total = np.zeros((240, 480))
    for n in range(int(np.floor(start)), int(np.floor(end)) + 1):
        weight = min(end, n + 1) - max(start, n)
        if weight > 0:
            total += weight * (page(n) / 255) ** 2.2
    grey = 255 * (total / (end - start)) ** (1 / 2.2)
    grey = np.clip(grey + np.random.default_rng(0).normal(0, 3, grey.shape), 0, 255)
    return np.repeat(grey.astype(np.uint8)[:, :, None], 3, axis=2)


@pytest.mark.parametrize("phase", [0.0, 0.13, 0.25, 0.5, 0.75, 0.9])
@pytest.mark.parametrize("length_ms", [8.33, 16.66])
def test_the_timecode_is_readable_whatever_the_phase(phase, length_ms):
    pytest.importorskip("cv2")
    tool = load("frame_accuracy")
    t = 8.2 + np.arange(45) / 30 + phase / 60  # the markers repeat within this time
    read = [tool.counts(tool.read_markers(exposure(x, length_ms / 1e3))) for x in t]
    ok = [bool(r) for r in read]
    assert np.mean(ok) >= 0.9
    f = tool.fit_timecode([r for r in read if r], (t - t[0])[ok])
    assert f["misread"] == 0
    assert f["worst_ms"] <= 1000 / 60
    assert f["step_ms"] < 5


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
