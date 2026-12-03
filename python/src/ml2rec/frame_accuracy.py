"""Checks that a video's encoded frames are the frames captured, at the times recorded.

The device test app saves raw copies of live camera frames (`docs/integration.md`, live frames)
next to the recording. A copy is a file `<raw_capture_time_ns>_<width>x<height>.nv12`: the
frame's sensor timestamp, as the recorded frame's `raw_capture_timestamp_ns`, and its NV12 pixels,
full range. A copy must match the decoded frame of the same timestamp, and clearly better than the
frames next to it, so a shift of one frame shows. The timecode check, which needs OpenCV, is in
`tools/device/frame_accuracy_check.py`.
"""

from __future__ import annotations

from dataclasses import dataclass
from pathlib import Path

import av
import numpy as np
from av.video.reformatter import ColorRange

from ml2rec.reader import Recording

COPY_PSNR_DB = 30.0
# By how much a copy must match its own frame better than the frames next to it.
COPY_MARGIN_DB = 3.0


@dataclass
class RawCopy:
    """One raw copy, as its file name describes it."""

    path: Path
    raw_capture_time_ns: int
    width: int
    height: int

    def rgb(self) -> np.ndarray:
        """The copy as RGB uint8."""
        yuv = np.fromfile(self.path, dtype=np.uint8)
        if yuv.size != self.width * self.height * 3 // 2:
            raise ValueError(
                f"{self.path.name}: {yuv.size} bytes, not a {self.width}x{self.height} NV12"
            )
        return nv12_to_rgb(yuv.reshape(self.height * 3 // 2, self.width))


@dataclass
class CopyMatch:
    """How one raw copy compares with the recorded frames."""

    copy: RawCopy
    index: int  # of the recorded frame with its timestamp; -1 if there is none
    psnr_db: float  # against that frame
    neighbour_psnr_db: list[float]  # against the frames before and after it

    @property
    def ok(self) -> bool:
        """Whether the copy matches its own frame, and clearly better than the frames next to it."""
        return (
            self.index >= 0
            and self.psnr_db >= COPY_PSNR_DB
            and all(self.psnr_db >= n + COPY_MARGIN_DB for n in self.neighbour_psnr_db)
        )


def nv12_to_rgb(yuv: np.ndarray) -> np.ndarray:
    """An NV12 image, (height * 3 / 2, width) bytes of full-range BT.601, as RGB uint8."""
    frame = av.VideoFrame.from_ndarray(yuv, format="nv12")
    frame.color_range = ColorRange.JPEG  # camera frames are full range
    return frame.to_ndarray(format="rgb24")


def rgb_to_nv12(rgb: np.ndarray) -> np.ndarray:
    """The inverse of nv12_to_rgb, up to rounding."""
    frame = av.VideoFrame.from_ndarray(np.ascontiguousarray(rgb), format="rgb24")
    nv12 = frame.reformat(format="nv12", dst_color_range=ColorRange.JPEG)
    return nv12.to_ndarray()


def psnr(a: np.ndarray, b: np.ndarray) -> float:
    """Peak signal-to-noise ratio of two uint8 images, in dB; 99 for equal ones."""
    mse = np.mean((a.astype(np.float64) - b.astype(np.float64)) ** 2)
    return 99.0 if mse == 0 else float(10 * np.log10(255.0**2 / mse))


def raw_copies(folder: str | Path) -> list[RawCopy]:
    """The raw copies in a folder, by timestamp."""
    copies = []
    for path in Path(folder).glob("*.nv12"):
        stamp, size = path.stem.split("_")
        width, height = map(int, size.split("x"))
        copies.append(RawCopy(path, int(stamp), width, height))
    return sorted(copies, key=lambda c: c.raw_capture_time_ns)


def match_raw_copies(rec: Recording, label: str, folder: str | Path) -> list[CopyMatch]:
    """Compares each raw copy with the decoded frame of its timestamp and with its neighbours."""
    video = rec.video(label)
    index = {int(t): i for i, t in enumerate(video.table["raw_capture_timestamp_ns"])}
    matches = []
    for copy in raw_copies(folder):
        i = index.get(copy.raw_capture_time_ns, -1)
        if i < 0:
            matches.append(CopyMatch(copy, -1, float("nan"), []))
            continue
        rgb = copy.rgb()
        neighbours = [psnr(video.frame(k), rgb) for k in (i - 1, i + 1) if 0 <= k < len(video)]
        matches.append(CopyMatch(copy, i, psnr(video.frame(i), rgb), neighbours))
    return matches


def presentation_time_mismatches(rec: Recording, label: str) -> tuple[int, int]:
    """(frames whose encoder presentation time is not their capture time, frames).

    The presentation time is the sensor timestamp for frames a camera drew into the encoder, and the
    capture time for frames the core queued.
    """
    t = rec.table(label)
    source = rec.configuration(label).get("capture_source", "")
    key = t["raw_capture_timestamp_ns"] if "camera2" in source else t["capture_timestamp_ns"]
    pts = np.asarray(t["encoder_pts_us"], dtype=np.int64)
    return int(np.sum(pts != np.asarray(key, dtype=np.int64) // 1000)), len(pts)


def counts_balance(rec: Recording, label: str) -> tuple[bool, dict[str, int]]:
    """Whether frames in = frames written + frames dropped, at the last stats record."""
    c = rec.final_counts().get(label)
    if c is None:
        return False, {}
    return c["frames_in"] == c["frames_written"] + c["frames_dropped"], c
