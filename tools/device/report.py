"""Summarises one device test run: the health check, frame and main-thread timing, writer
throughput, drops, video timing, and the device metrics sampled over adb. Prints Markdown for
docs/measurements/.

usage: python tools/device/report.py artifacts/device/<run>
"""

import csv
import sys
from pathlib import Path

import numpy as np

from ml2rec.check import check, format_result
from ml2rec.reader import Recording


def pct(a, q) -> float:
    return float(np.percentile(a, q)) if len(a) else float("nan")


def main() -> None:
    run = Path(sys.argv[1])
    vrs = run / "device" / "recording.vrs"
    print(f"# Device test run {run.name}\n")
    log = run / "device" / "log.txt"
    if log.exists():
        print("## App log\n\n```\n" + log.read_text()[-3000:] + "\n```\n")
    if not vrs.exists():
        print("no recording.vrs")
        return
    print(f"File: {vrs.stat().st_size / 1e6:.1f} MB\n")
    result = check(vrs)
    print("## Health check\n\n```\n" + format_result(result) + "\n```\n")
    rec = Recording(vrs)
    print("## Timing\n")
    print("| measure | median | p95 | p99 | max |\n|---|---|---|---|---|")
    if rec.has("unity_frame"):
        u = rec.table("unity_frame")
        dt = np.diff(u["capture_timestamp_ns"]) * 1e-6
        rows = {
            "Unity frame interval (ms)": dt,
            "CPU main thread (ms)": u["cpu_main_thread_ms"],
            "GPU frame (ms)": u["gpu_frame_ms"],
            "capture code on main thread (ms)": u["main_thread_capture_ms"],
            "native write_frame (ms)": u["native_write_frame_ms"],
        }
        for name, a in rows.items():
            a = np.asarray(a, dtype=float)
            a = a[np.isfinite(a)]
            print(
                f"| {name} | {pct(a, 50):.2f} | {pct(a, 95):.2f} | {pct(a, 99):.2f} | "
                f"{(a.max() if len(a) else float('nan')):.2f} |"
            )
        fps = 1e3 / np.median(dt) if len(dt) else float("nan")
        slow = int(np.sum(dt > 1.5 * 1e3 / 60))
        gc = np.asarray(u["gc_allocated_bytes"], dtype=float)
        print(
            f"\nApp frame rate {fps:.1f} fps; {slow} frames over 25 ms; managed heap "
            f"{gc[0] / 1e6:.1f} -> {gc[-1] / 1e6:.1f} MB.\n"
        )
    for s in rec.streams:
        if not s.stream_id.startswith("214-"):
            continue
        v = rec.table(s.label)
        t = v["capture_timestamp_ns"]
        arrival = (v["arrival_timestamp_ns"] - t) * 1e-6
        written = (v["write_timestamp_ns"] - t) * 1e-6
        cfg = rec.configuration(s.label)
        print(f"### {s.label} ({cfg.get('encoder_name', '?')}, {cfg.get('capture_source', '?')})\n")
        dur = (t[-1] - t[0]) * 1e-9 if len(t) > 1 else float("nan")
        print(f"- {len(t)} frames over {dur:.1f} s = {(len(t) - 1) / dur:.2f} fps")
        print(
            f"- capture -> metadata arrival: median {pct(arrival, 50):.1f} ms, "
            f"p99 {pct(arrival, 99):.1f}"
        )
        print(
            f"- capture -> record written: median {pct(written, 50):.1f} ms, "
            f"p99 {pct(written, 99):.1f}"
        )
        print(
            f"- intrinsics valid {np.mean(v['intrinsics_valid']):.1%}, "
            f"pose valid {np.mean(v['pose_valid']):.1%}"
        )
        raw = v["raw_capture_timestamp_ns"]
        print(
            f"- raw time - capture time: median {pct((raw - t) * 1e-6, 50):.3f} ms "
            f"(a constant offset is the clock offset; spread is jitter)\n"
        )
    if rec.has("stats"):
        st = rec.table("stats")
        labels = rec.configuration("stats").get("stream_labels", [])
        ts = st["capture_timestamp_ns"]
        b = np.asarray(st["bytes_written"], dtype=float).sum(axis=1)
        mbps = np.diff(b) / np.diff(ts * 1e-9) / 1e6
        print(f"## Writer\n\n- record bytes: median {pct(mbps, 50):.2f} MB/s, max {mbps.max():.2f}")
        print(f"- writer queue: max {np.max(st['writer_queue_bytes']) / 1e6:.1f} MB")
        cpu = np.asarray(st["process_user_cpu_s"]) + np.asarray(st["process_system_cpu_s"])
        wall = (ts[-1] - ts[0]) * 1e-9
        print(f"- process CPU: {(cpu[-1] - cpu[0]) / wall:.2f} cores average\n")
        last = {k: st[k][-1] for k in ("frames_in", "frames_written", "frames_dropped")}
        print("| stream | in | written | dropped |\n|---|---|---|---|")
        for i, label in enumerate(labels):
            print(
                f"| {label} | {last['frames_in'][i]} | {last['frames_written'][i]} | "
                f"{last['frames_dropped'][i]} |"
            )
        print()
    metrics = run / "metrics.csv"
    if metrics.exists():
        rows = list(csv.DictReader(metrics.open()))
        print("## Device (adb, 1 Hz)\n\n| metric | mean | max |\n|---|---|---|")
        for key in rows[0] if rows else []:
            if key.endswith("_busy_pct") or key.startswith("temp_") or key.startswith("app_"):
                vals = np.array([float(r[key]) for r in rows if r.get(key) not in ("", None)])
                if len(vals):
                    print(f"| {key} | {vals.mean():.2f} | {vals.max():.2f} |")


if __name__ == "__main__":
    main()
