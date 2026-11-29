"""Synthetic inputs for tests: H.265 clips whose frames carry their own index."""

from __future__ import annotations

import struct
from fractions import Fraction
from pathlib import Path

import numpy as np

CODE_BITS = 16
CELL = 16


def frame_with_code(index: int, width: int, height: int) -> np.ndarray:
    """An RGB frame with `index` drawn as a row of black and white cells along the top."""
    img = np.full((height, width, 3), 64, dtype=np.uint8)
    img[CELL * 2 :, :, 0] = (index * 7) % 255
    for bit in range(CODE_BITS):
        value = 255 if (index >> bit) & 1 else 0
        x = bit * CELL
        img[0:CELL, x : x + CELL] = value
    return img


def read_code(img: np.ndarray) -> int:
    """Inverse of frame_with_code: reads the index back from a decoded RGB frame."""
    index = 0
    for bit in range(CODE_BITS):
        x = bit * CELL
        cell = img[CELL // 4 : 3 * CELL // 4, x + CELL // 4 : x + 3 * CELL // 4]
        if cell.mean() > 128:
            index |= 1 << bit
    return index


def write_packets(
    path: Path, frames: int, width: int = 640, height: int = 480, fps: int = 30, gop: int = 30
) -> None:
    """Encodes `frames` coded frames as H.265 and writes them as [u32 size][u8 key][bytes]."""
    import av

    codec = av.CodecContext.create("libx265", "w")
    codec.width = width
    codec.height = height
    codec.pix_fmt = "yuv420p"
    codec.time_base = Fraction(1, fps)
    codec.framerate = Fraction(fps, 1)
    codec.options = {
        "x265-params": f"keyint={gop}:min-keyint={gop}:bframes=0:repeat-headers=1:log-level=error",
        "preset": "ultrafast",
    }
    with open(path, "wb") as out:

        def emit(packets):
            for p in packets:
                data = bytes(p)
                out.write(struct.pack("<IB", len(data), 1 if p.is_keyframe else 0))
                out.write(data)

        for i in range(frames):
            frame = av.VideoFrame.from_ndarray(frame_with_code(i, width, height), format="rgb24")
            frame.pts = i
            emit(codec.encode(frame))
        emit(codec.encode(None))
