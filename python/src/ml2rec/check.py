"""Health check for a recording, modelled on Aria's VrsHealthCheck.

A recording that was not stopped cleanly fails: its end is missing, whatever the rest looks like.
Each stream with a known rate is checked for gaps (a gap longer than gap_factor x the period
counts its missing samples as drops), rate error, time order and the core's own drop counters.
A stream that recorded nothing, misses the start or the end of the recording, or holds only blank
pictures fails.
Thresholds live in versioned JSON files; results are PASS, WARN or FAIL (exit codes 0, 1, 2).
"""

from __future__ import annotations

import json
from dataclasses import asdict, dataclass, field
from importlib import resources
from pathlib import Path

import numpy as np

from .reader import Recording

LEVELS = ("PASS", "WARN", "FAIL")


def load_thresholds(path: str | Path | None = None) -> dict:
    if path is not None:
        return json.loads(Path(path).read_text())
    return json.loads(
        resources.files("ml2rec").joinpath("data/check_thresholds_v1.json").read_text()
    )


@dataclass
class StreamResult:
    label: str
    stream_id: str
    status: str = "PASS"
    samples: int = 0
    duration_s: float = 0.0
    nominal_rate_hz: float | None = None
    measured_rate_hz: float | None = None
    unique_samples: int | None = None
    gap_drops: int = 0
    out_of_order: int = 0
    native_dropped: int | None = None
    messages: list[str] = field(default_factory=list)

    def flag(self, level: str, message: str) -> None:
        self.messages.append(f"{level}: {message}")
        if LEVELS.index(level) > LEVELS.index(self.status):
            self.status = level


@dataclass
class CheckResult:
    path: str
    status: str
    thresholds_version: int
    streams: list[StreamResult]
    messages: list[str]

    def to_json(self) -> str:
        return json.dumps(asdict(self), indent=2)


def _times(rec: Recording, label: str) -> np.ndarray:
    t = rec.table(label)
    for key in ("capture_timestamp_ns", "tracker_timestamp_ns", "monotonic_timestamp_ns"):
        if key in t:
            return np.asarray(t[key], dtype=np.int64)
    return np.rint(np.asarray(t["record_timestamp_s"]) * 1e9).astype(np.int64)


def _nominal_rate(rec: Recording, label: str, thresholds: dict) -> float | None:
    if label in thresholds["nominal_rate_hz"]:
        return float(thresholds["nominal_rate_hz"][label])
    config = rec.configuration(label)
    rate = config.get("nominal_rate") or config.get("nominal_rate_hz")
    return float(rate) if rate else None


def _native_drops(rec: Recording) -> dict[str, tuple[int, int]]:
    if not rec.has("stats"):
        return {}
    labels = rec.configuration("stats").get("stream_labels", [])
    t = rec.table("stats")
    if "frames_dropped" not in t or len(t["record_timestamp_s"]) == 0:
        return {}
    dropped = list(t["frames_dropped"][-1])
    offered = list(t["frames_in"][-1])
    return {lab: (int(d), int(n)) for lab, d, n in zip(labels, dropped, offered, strict=False)}


def _check_pictures(rec: Recording, label: str, r: StreamResult, thresholds: dict) -> None:
    video = rec.video(label)
    keys = np.flatnonzero(np.asarray(video.table["image_key_frame_index"]) == 0)
    if len(keys) == 0:
        return
    n = min(int(thresholds["blank_samples"]), len(keys))
    picks = keys[np.linspace(0, len(keys) - 1, n).round().astype(int)]
    try:
        # Per channel: a flat colour is blank too, whatever its tint.
        contrast = [float(video.frame(int(i)).std(axis=(0, 1)).max()) for i in np.unique(picks)]
    except Exception as e:  # any decoder error means the video cannot be used
        r.flag("FAIL", f"video does not decode: {e}")
        return
    if max(contrast) < thresholds["blank_contrast"]:
        r.flag("FAIL", f"video is blank: {len(contrast)} of {len(contrast)} sampled pictures")


def check_stream(
    rec: Recording,
    label: str,
    thresholds: dict,
    native: dict[str, tuple[int, int]],
    span_ns: tuple[int, int] | None = None,
) -> StreamResult:
    s = rec.stream(label)
    r = StreamResult(label=label, stream_id=s.stream_id)
    t = _times(rec, label)
    r.samples = len(t)
    if r.samples == 0:
        r.flag("FAIL", "no data records")
        return r
    r.duration_s = float(t[-1] - t[0]) * 1e-9
    if span_ns is not None:
        late = (int(t.min()) - span_ns[0]) * 1e-9
        early = (span_ns[1] - int(t.max())) * 1e-9
        if late > thresholds["edge_missing_s"]:
            r.flag("FAIL", f"starts {late:.1f} s after the recording")
        if early > thresholds["edge_missing_s"]:
            r.flag("FAIL", f"ends {early:.1f} s before the recording")
    dt = np.diff(t)
    r.out_of_order = int(np.sum(dt < 0))
    if r.out_of_order:
        r.flag("FAIL", f"{r.out_of_order} samples out of time order")
    unique = np.unique(t)
    r.unique_samples = len(unique)
    if len(unique) < len(t):
        r.flag("WARN", f"{len(t) - len(unique)} repeated timestamps (same sample read twice)")
    rate = _nominal_rate(rec, label, thresholds)
    r.nominal_rate_hz = rate
    if r.duration_s > 0:
        r.measured_rate_hz = (len(unique) - 1) / r.duration_s
    if rate and len(unique) > 2:
        period = 1e9 / rate
        gaps = np.diff(unique)
        long = gaps > thresholds["gap_factor"] * period
        r.gap_drops = int(np.sum(np.rint(gaps[long] / period) - 1))
        expected = len(unique) + r.gap_drops
        fraction = r.gap_drops / max(expected, 1)
        if fraction > thresholds["drop_fraction_fail"]:
            r.flag("FAIL", f"{r.gap_drops} samples missing ({fraction:.1%})")
        elif fraction > thresholds["drop_fraction_warn"]:
            r.flag("WARN", f"{r.gap_drops} samples missing ({fraction:.1%})")
        median = float(np.median(gaps))
        error = abs(median - period) / period
        if error > thresholds["rate_tolerance"]:
            r.flag(
                "WARN", f"median period {median * 1e-6:.2f} ms vs nominal {period * 1e-6:.2f} ms"
            )
    if label in native:
        dropped, offered = native[label]
        r.native_dropped = dropped
        if dropped:
            r.flag("WARN", f"core dropped {dropped} of {offered} offered samples")
    if s.stream_id.startswith("214-"):
        key = rec.table(label).get("image_key_frame_index")
        if key is not None and len(key) and int(key[0]) != 0:
            r.flag("FAIL", "first video record is not a keyframe")
        _check_pictures(rec, label, r, thresholds)
    return r


def check(path: str | Path, thresholds: dict | None = None) -> CheckResult:
    thresholds = thresholds or load_thresholds()
    rec = Recording(path)
    messages = []
    status = "PASS"
    if rec.file_tags.get("device_type") != "MagicLeap2":
        messages.append("WARN: file tag device_type is not MagicLeap2")
        status = "WARN"
    native = _native_drops(rec)
    labels = [s.label for s in rec.streams if s.label != "stats"]
    if not labels:
        messages.append("FAIL: no streams")
        status = "FAIL"
    stats = rec.table("stats") if rec.has("stats") else {}
    if not np.any(stats.get("clean_stop", False)):
        messages.append("FAIL: the recording was not stopped cleanly, so its end is missing")
        status = "FAIL"
    if not native:
        messages.append("WARN: no drop counters")
        status = max(status, "WARN", key=LEVELS.index)
    times = [t for t in (_times(rec, lab) for lab in labels) if len(t)]
    span = (int(min(t.min() for t in times)), int(max(t.max() for t in times))) if times else None
    results = []
    for label in labels:
        res = check_stream(rec, label, thresholds, native, span)
        results.append(res)
        if LEVELS.index(res.status) > LEVELS.index(status):
            status = res.status
    return CheckResult(str(path), status, thresholds["version"], results, messages)


def format_result(result: CheckResult) -> str:
    lines = [f"{result.status}  {result.path}"]
    lines += [f"  {m}" for m in result.messages]
    for r in result.streams:
        rate = f"{r.measured_rate_hz:.2f} Hz" if r.measured_rate_hz else "-"
        nominal = f"/{r.nominal_rate_hz:g}" if r.nominal_rate_hz else ""
        lines.append(
            f"  {r.status:4}  {r.label:16} {r.stream_id:7} n={r.samples:<7} "
            f"{rate}{nominal}  gaps={r.gap_drops}"
        )
        lines += [f"        {m}" for m in r.messages]
    return "\n".join(lines)
