"""The frame-accuracy test for one recording of the timecode page (docs/design.md, section 4.5).

Record with live frames on and `raw 10` (tools/device/README.md), the camera on the page that
timecode_page.py writes. Pass if all hold:
 1. every output frame's presentation time matches its capture time exactly;
 2. outputs = inputs - counted drops;
 3. every raw copy of a live frame matches the decoded frame of its timestamp: PSNR >= 30 dB,
    clearly above that of the frames next to it (so the scene must be changing), and the same
    markers where both can be read;
 4. the decoded timecode agrees with capture time within one display frame (residual of a linear fit
    of the count against capture time) and does not step. Frames whose count is far off the line are
    misread markers: they are counted, and more than MISREAD_LIMIT of the readable ones fail. With
    fewer than READ_LIMIT of the frames readable the test says nothing (exit 2).

usage: python tools/device/frame_accuracy_check.py artifacts/device/<run> [--label rgb_cv]
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

import cv2
import numpy as np

from ml2rec.frame_accuracy import (
    counts_balance,
    match_raw_copies,
    presentation_time_mismatches,
)
from ml2rec.reader import Recording

sys.path.insert(0, str(Path(__file__).resolve().parent))
from timecode_page import DICTIONARY, PERIOD  # noqa: E402

DISPLAY_FRAME_MS = 1000 / 60
MISREAD_MS = 100  # a code further than this off the line is a misread marker
MISREAD_LIMIT = 0.10
READ_LIMIT = 0.5
STEP_LIMIT_MS = 10  # the running median of the residual may wander this much


def make_detector() -> cv2.aruco.ArucoDetector:
    parameters = cv2.aruco.DetectorParameters()
    # A marker blended from two counts must not be corrected into a third one.
    parameters.errorCorrectionRate = 0.0
    return cv2.aruco.ArucoDetector(cv2.aruco.getPredefinedDictionary(DICTIONARY), parameters)


DETECTOR = make_detector()


def read_markers(rgb: np.ndarray) -> list[int]:
    _, ids, _ = DETECTOR.detectMarkers(cv2.cvtColor(rgb, cv2.COLOR_RGB2GRAY))
    return [] if ids is None else sorted(int(i) for i in ids.flatten())


def counts(ids: list[int]) -> list[float]:
    """The display's count at the middle of the exposure, modulo PERIOD: every reading there is.

    Count n lasts from n to n + 1. Both markers readable: the exposure saw one count, n, and its
    middle is n + 0.5 on average. One readable: the other was changing, which it does one count
    after this one did, so the middle is at that change.
    """
    even = [2 * i for i in ids if i < 500]
    odd = [2 * (i - 500) + 1 for i in ids if i >= 500]
    if len(even) == len(odd) == 1:
        if (odd[0] - even[0]) % PERIOD == 1:
            return [odd[0] + 0.5]
        if (even[0] - odd[0]) % PERIOD == 1:
            return [even[0] + 0.5]
    return [(v + 1.0) % PERIOD for v in even + odd]


def fit_timecode(readings: list[list[float]], t_s: np.ndarray) -> dict:
    """Fits count = rate * t + offset to each frame's readings (counts modulo PERIOD), ignoring
    misread markers. Residuals are in milliseconds."""
    flat = np.array([(c, t) for r, t in zip(readings, t_s, strict=True) for c in r])
    # Where most readings agree, for a count of 60 per second.
    offsets = np.sort((flat[:, 0] - 60.0 * flat[:, 1]) % PERIOD)
    ends = np.searchsorted(offsets, offsets + 12, side="right")
    best = int(np.argmax(ends - np.arange(len(offsets))))
    offset = float(np.median(offsets[best : ends[best]]))
    # Undo the wrap, and keep each frame's reading nearest to that line.
    codes = []
    for r, t in zip(readings, t_s, strict=True):
        line = 60.0 * t + offset
        unwrapped = [c + PERIOD * round((line - c) / PERIOD) for c in r]
        codes.append(min(unwrapped, key=lambda c: abs(c - line)))  # noqa: B023
    codes = np.array(codes)
    rate = 60.0
    good = np.ones(len(codes), bool)
    for _ in range(3):  # the first pass assumes 60 per second; the next ones refine it
        residual_ms = (codes - (rate * t_s + offset)) / rate * 1e3
        good = np.abs(residual_ms) < MISREAD_MS
        if good.sum() < 2:
            break
        rate, offset = np.polyfit(t_s[good], codes[good], 1)
    residual_ms = (codes - (rate * t_s + offset)) / rate * 1e3
    good = np.abs(residual_ms) < MISREAD_MS
    # A line fit tilts to hide a step, so it is looked for against the page's own 60 per second.
    at_60 = (codes[good] - 60.0 * t_s[good]) / 60.0 * 1e3
    window = min(31, len(at_60))
    starts = range(len(at_60) - window + 1) if window else []
    medians = [np.median(at_60[i : i + window]) for i in starts]
    return {
        "step_ms": float(np.ptp(medians)) if len(medians) else float("inf"),
        "rate_hz": float(rate),
        "good": int(good.sum()),
        "misread": int((~good).sum()),
        "worst_ms": float(np.max(np.abs(residual_ms[good]))) if good.any() else float("inf"),
    }


def timecode_passes(fit: dict) -> bool:
    misread = fit["misread"] / max(1, fit["good"] + fit["misread"])
    return (
        fit["worst_ms"] <= DISPLAY_FRAME_MS
        and misread <= MISREAD_LIMIT
        and fit["step_ms"] <= STEP_LIMIT_MS
    )


def find_recording(device: Path) -> Path:
    """The run's recording: `recording.vrs` in the device folder, or in the session folder there."""
    direct = device / "recording.vrs"
    if direct.exists():
        return direct
    found = sorted(device.glob("*/recording.vrs"))
    if len(found) != 1:
        raise SystemExit(f"{device}: expected one recording, found {[str(f) for f in found]}")
    return found[0]


def main() -> int:
    p = argparse.ArgumentParser()
    p.add_argument("run")
    p.add_argument("--label", default="rgb_cv")
    a = p.parse_args()
    device = Path(a.run) / "device"
    rec = Recording(find_recording(device))
    video = rec.video(a.label)
    ok = True

    mismatched, frames = presentation_time_mismatches(rec, a.label)
    print(f"1. pts matches capture time: {frames - mismatched}/{frames}")
    ok &= mismatched == 0

    balanced, c = counts_balance(rec, a.label)
    print(
        f"2. in {c.get('frames_in')} = written {c.get('frames_written')} "
        f"+ dropped {c.get('frames_dropped')}: {balanced}"
    )
    ok &= balanced

    matches = match_raw_copies(rec, a.label, device / f"raw_{a.label}")
    bad = 0
    for m in matches:
        if not m.ok:
            bad += 1
            continue
        a_ids, b_ids = read_markers(video.frame(m.index)), read_markers(m.copy.rgb())
        bad += len(a_ids) == len(b_ids) == 2 and a_ids != b_ids
    print(f"3. raw copies matching their decoded frame: {len(matches) - bad}/{len(matches)}")
    ok &= bad == 0 and len(matches) > 0

    read = [(counts(read_markers(video.frame(j))), j) for j in range(len(video))]
    read = [(c, int(video.timestamps_ns[j])) for c, j in read if c]
    if len(read) < READ_LIMIT * len(video):
        print(f"4. only {len(read)}/{len(video)} frames have a readable timecode")
        return 2
    times = np.array([ns for _, ns in read])
    fit = fit_timecode([c for c, _ in read], (times - times[0]) * 1e-9)
    misread = fit["misread"] / (fit["good"] + fit["misread"])
    print(
        f"4. timecode read on {fit['good']}/{len(video)} frames, {fit['misread']} misread "
        f"({misread:.1%}, limit {MISREAD_LIMIT:.0%}); display rate {fit['rate_hz']:.3f} Hz; "
        f"max residual {fit['worst_ms']:.1f} ms (limit {DISPLAY_FRAME_MS:.1f}); "
        f"largest step {fit['step_ms']:.1f} ms (limit {STEP_LIMIT_MS})"
    )
    ok &= timecode_passes(fit)
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
