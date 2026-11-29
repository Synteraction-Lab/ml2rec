"""The frame-accuracy test for one recording of the timecode page (design section 4.5).

Pass if all hold:
 1. every output frame's presentation time matches its capture time exactly;
 2. outputs = inputs - counted drops;
 3. every saved twin frame matches its decoded frame: PSNR >= 30 dB, clearly above that of the
    frames next to it (so the scene must be changing), and the same markers where both can be read;
 4. the decoded timecode agrees with capture time within one display frame (residual of a
    linear fit of the count against capture time) and does not step. Frames whose count is far
    off the line are misread markers: they are counted, and more than MISREAD_LIMIT of the readable
    ones fail. With fewer than READ_LIMIT of the frames readable the test says nothing (exit 2).

usage: python tools/device/frame_accuracy.py artifacts/device/<run> [--label rgb_cv]
"""

import argparse
import sys
from pathlib import Path

import av
import cv2
import numpy as np
from av.video.reformatter import ColorRange

from ml2rec.reader import Recording

sys.path.insert(0, str(Path(__file__).resolve().parent))
from timecode_page import DICTIONARY, PERIOD  # noqa: E402

DISPLAY_FRAME_MS = 1000 / 60
MISREAD_MS = 100  # a code further than this off the line is a misread marker
MISREAD_LIMIT = 0.10
READ_LIMIT = 0.5
TWIN_PSNR_DB = 30
TWIN_MARGIN_DB = 3  # by how much a twin must match its own frame better than the neighbours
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


def nv12_to_rgb(path: Path) -> np.ndarray:
    w, h = map(int, path.stem.split("_")[-1].split("x"))
    yuv = np.fromfile(path, dtype=np.uint8).reshape(h * 3 // 2, w)
    frame = av.VideoFrame.from_ndarray(yuv, format="nv12")
    frame.color_range = ColorRange.JPEG  # camera frames are full range
    return frame.to_ndarray(format="rgb24")


def psnr(a: np.ndarray, b: np.ndarray) -> float:
    mse = np.mean((a.astype(float) - b.astype(float)) ** 2)
    return 99.0 if mse == 0 else 10 * np.log10(255**2 / mse)


def same_frame(decoded: np.ndarray, twin: np.ndarray, neighbours: list[np.ndarray]) -> bool:
    own = psnr(decoded, twin)
    a, b = read_markers(decoded), read_markers(twin)
    return (
        own >= TWIN_PSNR_DB
        and all(own >= psnr(n, twin) + TWIN_MARGIN_DB for n in neighbours)
        and not (len(a) == len(b) == 2 and a != b)
    )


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


def main() -> int:
    p = argparse.ArgumentParser()
    p.add_argument("run")
    p.add_argument("--label", default="rgb_cv")
    a = p.parse_args()
    run = Path(a.run)
    rec = Recording(run / "device" / "recording.vrs")
    video = rec.video(a.label)
    t = video.table
    source = rec.configuration(a.label).get("capture_source", "")
    ok = True

    # 1. Presentation time round trip.
    key = t["raw_capture_timestamp_ns"] if "camera2" in source else t["capture_timestamp_ns"]
    mismatch = int(np.sum(t["encoder_pts_us"] != key // 1000))
    print(f"1. pts matches capture time: {len(t['encoder_pts_us']) - mismatch}/{len(key)}")
    ok &= mismatch == 0

    # 2. Counts.
    c = rec.final_counts()[a.label]
    n_in, n_out, n_drop = c["frames_in"], c["frames_written"], c["frames_dropped"]
    print(f"2. in {n_in} = written {n_out} + dropped {n_drop}: {n_in == n_out + n_drop}")
    ok &= n_in == n_out + n_drop

    # 3. Twins.
    twins = sorted((run / "device" / f"twin_{a.label}").glob("*.nv12"))
    raw_index = {int(r): j for j, r in enumerate(t["raw_capture_timestamp_ns"])}
    bad = 0
    for path in twins:
        j = raw_index.get(int(path.stem.split("_")[0]))
        if j is None:
            bad += 1
            continue
        neighbours = [video.frame(k) for k in (j - 1, j + 1) if 0 <= k < len(video)]
        bad += not same_frame(video.frame(j), nv12_to_rgb(path), neighbours)
    print(f"3. twins matching their decoded frame: {len(twins) - bad}/{len(twins)}")
    ok &= bad == 0 and len(twins) > 0

    # 4. Timecode against capture time.
    read = [(counts(read_markers(video.frame(j))), j) for j in range(len(video))]
    read = [(c, int(t["capture_timestamp_ns"][j])) for c, j in read if c]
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
    ok &= (
        fit["worst_ms"] <= DISPLAY_FRAME_MS
        and misread <= MISREAD_LIMIT
        and fit["step_ms"] <= STEP_LIMIT_MS
    )
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
