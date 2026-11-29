"""The frame-accuracy test for one recording of the timecode page (design section 4.5).

Pass if all hold:
 1. every output frame's presentation time matches its capture time exactly;
 2. outputs = inputs - counted drops;
 3. every saved twin frame matches its decoded frame (same markers, PSNR >= 30 dB);
 4. the decoded timecode agrees with capture time within one display frame (residual of a
    linear fit of marker count against capture time).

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

DISPLAY_FRAME_MS = 1000 / 60


def read_timecode(rgb: np.ndarray):
    gray = cv2.cvtColor(rgb, cv2.COLOR_RGB2GRAY)
    detector = cv2.aruco.ArucoDetector(cv2.aruco.getPredefinedDictionary(cv2.aruco.DICT_4X4_1000))
    corners, ids, _ = detector.detectMarkers(gray)
    if ids is None or len(ids) < 2:
        return None
    pts = sorted(zip([c[0][:, 0].mean() for c in corners], ids.flatten().tolist()))
    low, high = pts[0][1], pts[-1][1]  # left marker = n % 1000, right = n // 1000
    return high * 1000 + low


def nv12_to_rgb(path: Path) -> np.ndarray:
    w, h = map(int, path.stem.split("_")[-1].split("x"))
    yuv = np.fromfile(path, dtype=np.uint8).reshape(h * 3 // 2, w)
    frame = av.VideoFrame.from_ndarray(yuv, format="nv12")
    frame.color_range = ColorRange.JPEG  # camera frames are full range
    return frame.to_ndarray(format="rgb24")


def psnr(a: np.ndarray, b: np.ndarray) -> float:
    mse = np.mean((a.astype(float) - b.astype(float)) ** 2)
    return 99.0 if mse == 0 else 10 * np.log10(255**2 / mse)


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
    st = rec.table("stats")
    labels = rec.configuration("stats")["stream_labels"]
    i = labels.index(a.label)
    n_in, n_out, n_drop = (int(st[k][-1][i]) for k in ("frames_in", "frames_written", "frames_dropped"))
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
        decoded, twin = video.frame(j), nv12_to_rgb(path)
        same = read_timecode(decoded) == read_timecode(twin) and psnr(decoded, twin) >= 30
        bad += not same
    print(f"3. twins matching their decoded frame: {len(twins) - bad}/{len(twins)}")
    ok &= bad == 0 and len(twins) > 0

    # 4. Timecode against capture time.
    codes, times = [], []
    for j in range(len(video)):
        code = read_timecode(video.frame(j))
        if code is not None:
            codes.append(code)
            times.append(int(t["capture_timestamp_ns"][j]))
    if len(codes) < 10:
        print(f"4. only {len(codes)} frames with a readable timecode")
        return 2
    c, ts = np.array(codes, float), (np.array(times) - times[0]) * 1e-9
    slope, offset = np.polyfit(ts, c, 1)
    residual_ms = (c - (slope * ts + offset)) / slope * 1e3
    worst = float(np.max(np.abs(residual_ms)))
    print(f"4. timecode read on {len(codes)}/{len(video)} frames; display rate {slope:.2f} Hz; "
          f"max residual {worst:.1f} ms (limit {DISPLAY_FRAME_MS:.1f})")
    ok &= worst <= DISPLAY_FRAME_MS
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
