"""Summarises encoder_probe.json and decodes the sample streams the probe wrote, checking
that every decoded frame carries the index the probe drew into it, in order.

usage: python tools/device/encoder_report.py RUN_DIR/device
"""

import json
import sys
from pathlib import Path

import av
import numpy as np


def read_index(y: np.ndarray) -> int:
    """The probe draws the frame index as 16 cells of 32x32 along the top (Y 235 = 1, 16 = 0)."""
    index = 0
    for bit in range(16):
        if y[8:24, bit * 32 + 8 : bit * 32 + 24].mean() > 128:
            index |= 1 << bit
    return index


def decode(path: Path) -> list[int]:
    codec = "hevc" if path.suffix == ".h265" else "h264"
    ctx = av.CodecContext.create(codec, "r")
    data = path.read_bytes()
    out = []
    for packet in [*ctx.parse(data), *ctx.parse(None)]:  # None flushes the last frame
        for frame in ctx.decode(packet):
            out.append(read_index(frame.to_ndarray(format="gray")))
    for frame in ctx.decode(None):
        out.append(read_index(frame.to_ndarray(format="gray")))
    return out


def main() -> None:
    d = Path(sys.argv[1])
    report = json.loads((d / "encoder_probe.json").read_text())
    print("## Behaviour (1440x1080, 30 fps, 4 Mb/s VBR, 10 s in real time)\n")
    print(
        "| mime | encoder | out/in | busy drops | pts exact | pts increasing | delay (frames) | "
        "key on request | params on keys | CPU cores |"
    )
    print("|---|---|---|---|---|---|---|---|---|---|")
    for mime, r in report["behaviour"].items():
        print(
            f"| {mime} | {r['name']} | {r['frames_out']}/{r['frames_in']} | "
            f"{r['input_busy_drops']} | "
            f"{bool(r['pts_exact'])} | {bool(r['pts_strictly_increasing'])} | "
            f"{r['first_output_after_inputs']} ({r['first_output_ms']:.0f} ms) | "
            f"{r['keyframe_after_sync_request']} | "
            f"{bool(r['keyframes_start_with_parameter_sets'])} | "
            f"{r['cpu_cores_used']:.2f} |"
        )
    print("\n## Bitrate modes (HEVC)\n")
    for mode, r in report["bitrate_modes"].items():
        print(
            f"- {mode}: configured={bool(r['configured'])} started={bool(r['started'])} "
            f"bytes/frame={r['bytes_per_frame']}"
        )
    print("\n## Bitrates (HEVC, 90 frames)\n")
    for b in report["bitrates"]:
        r = b["run"]
        print(
            f"- {b['bitrate_bps'] / 1e6:g} Mb/s: {r['bytes_per_frame']} bytes/frame, "
            f"CPU {r['cpu_cores_used']:.2f} cores"
        )
    print("\n## Session limits\n")
    for s in report["session_limits"]:
        print(
            f"- {s['mime']} {s['width']}x{s['height']}: {s['started']} started "
            f"(tried {s['tried_up_to']}, first failure: {s['first_failure'] or 'none'})"
        )
    print(f"\n## Perception\n\n{report['perception']}\n")
    print("## Decoded sample streams\n")
    for path in sorted(d.glob("probe_*.h26*")):
        indices = decode(path)
        expected = list(range(len(indices)))
        gaps = [i for i, (a, b) in enumerate(zip(indices, indices[1:], strict=False)) if b != a + 1]
        print(
            f"- {path.name}: {len(indices)} frames, first {indices[:3]}, "
            f"in order: {not gaps}, jumps at {gaps[:10]}"
            + ("" if indices[: len(expected)] == expected else " (indices do not start at 0)")
        )


if __name__ == "__main__":
    main()
