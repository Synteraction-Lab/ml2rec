"""Health check for a recording, modelled on Aria's VrsHealthCheck.

A recording that was not stopped cleanly fails: its end is missing, whatever the rest looks like.
So does a stream with fewer records than the core wrote.
Each stream with a known rate is checked for gaps (a gap longer than gap_factor x the period
counts its missing samples as drops), rate error, time order and the core's own drop counters.
A few single samples that the eye tracker skipped are listed as gaps and pass.
Video is decoded in a sample of its keyframe groups, or all of it on request.
A clock that steps against the recording's own is a warning.
A stream that recorded nothing, misses the start or the end of the recording, or holds mostly blank
pictures or invalid samples fails, and so does one whose times are far from when the core got them.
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
    config = rec.configuration(label)
    rate = (
        config.get("nominal_rate_hz")
        or config.get("sample_rate_hz")
        or thresholds["nominal_rate_hz"].get(label)
    )
    return float(rate) if rate else None


# XrSpaceLocationFlags: orientation and position valid, then tracked.
HEAD_VALID_AND_TRACKED = 0xF
# capture_time_source values (docs/format.md).
TIME_FROM_CALLER, TIME_FROM_SENSOR = 0, 2


def _valid_masks(rec: Recording, label: str) -> dict[str, tuple[np.ndarray, str]]:
    """What makes each sample usable: threshold name -> (mask, what the samples lack)."""
    t = {k: np.asarray(v) for k, v in rec.table(label).items()}
    if label == "eye_gaze":
        # An unworn headset reports valid gaze of low confidence.
        ok = t["gaze_valid"] & (t["poses_xr_result"] >= 0) & (t["gaze_confidence"] > 0)
        return {"gaze": (ok, "usable gaze (valid, above low confidence): was the headset worn?")}
    if label == "head_pose":
        ok = (t["xr_result"] >= 0) & (
            (t["xr_location_flags"] & HEAD_VALID_AND_TRACKED) == HEAD_VALID_AND_TRACKED
        )
        return {"head_pose": (ok, "a tracked head pose")}
    if "intrinsics_valid" in t and np.any(t["capture_time_source"] != TIME_FROM_CALLER):
        return {
            "intrinsics": (t["intrinsics_valid"], "intrinsics"),
            "camera_pose": (t["pose_valid"], "a camera pose"),
        }
    return {}


def _check_validity(rec: Recording, label: str, r: StreamResult, thresholds: dict) -> None:
    for name, (ok, what) in _valid_masks(rec, label).items():
        limits = thresholds["valid_fraction"][name]
        fraction = float(np.mean(ok))
        if fraction < limits["fail"] or fraction == 0:
            r.flag("FAIL", f"only {fraction:.1%} of the samples have {what}")
        elif fraction < limits["warn"]:
            r.flag("WARN", f"only {fraction:.1%} of the samples have {what}")


def _check_lag(rec: Recording, label: str, r: StreamResult, thresholds: dict) -> None:
    t = rec.table(label)
    source = t.get("capture_time_source")
    if "query_timestamp_ns" in t:
        lag = np.asarray(t["query_timestamp_ns"]) - _times(rec, label)
    elif source is not None and np.any(np.asarray(source) != TIME_FROM_CALLER):
        lag = np.asarray(t["arrival_timestamp_ns"]) - np.asarray(t["capture_timestamp_ns"])
        fallen_back = float(np.mean(np.asarray(source) == TIME_FROM_SENSOR))
        if fallen_back:
            r.flag("WARN", f"{fallen_back:.1%} of the frames have only the sensor's timestamp")
    else:
        return
    outside = np.mean((lag < 0) | (lag > thresholds["max_lag_s"] * 1e9))
    if outside > thresholds["drop_fraction_fail"]:
        r.flag(
            "FAIL",
            f"{outside:.1%} of the samples arrived before they were taken or more than "
            f"{thresholds['max_lag_s']} s later",
        )


def _check_clock(rec: Recording, label: str, r: StreamResult, thresholds: dict) -> None:
    """A clock that steps (UTC set by the network) makes conversions wrong around the step."""
    mono, other = rec.time_pairs(label.removeprefix("time_"))
    steps = np.abs(np.diff(np.asarray(other) - np.asarray(mono))) * 1e-6
    count = int(np.sum(steps > thresholds["clock_step_ms"]))
    if count:
        r.flag("WARN", f"the clock stepped {count} times, by up to {steps.max():.0f} ms")


def _check_pictures(
    rec: Recording, label: str, r: StreamResult, thresholds: dict, every_frame: bool
) -> None:
    """Decodes whole groups, each a keyframe and the frames that depend on it."""
    video = rec.video(label)
    keys = np.flatnonzero(np.asarray(video.table["image_key_frame_index"]) == 0)
    if len(keys) == 0:
        return
    ends = np.append(keys[1:], len(video))
    n = len(keys) if every_frame else min(int(thresholds["decoded_groups"]), len(keys))
    groups = np.unique(np.linspace(0, len(keys) - 1, n).round().astype(int))
    contrast, broken, error = [], 0, None
    for g in groups:
        try:
            # Per channel: a flat colour is blank too, whatever its tint.
            contrast.append(float(video.frame(int(keys[g])).std(axis=(0, 1)).max()))
            video.frame(int(ends[g]) - 1)  # decodes every frame of the group
        except Exception as e:  # any decoder error means these frames cannot be used
            broken, error = broken + 1, e
    if broken:
        r.flag("FAIL", f"video does not decode in {broken} of {len(groups)} groups: {error}")
    if not contrast:
        return
    blank = sum(c < thresholds["blank_contrast"] for c in contrast)
    message = f"video is blank: {blank} of {len(contrast)} sampled pictures"
    if blank / len(contrast) > thresholds["blank_fraction_fail"]:
        r.flag("FAIL", message)
    elif blank > 1 and blank / len(contrast) > thresholds["blank_fraction_warn"]:
        r.flag("WARN", message)


def check_stream(
    rec: Recording,
    label: str,
    thresholds: dict,
    counts: dict[str, dict[str, int]],
    span_ns: tuple[int, int] | None = None,
    every_frame: bool = False,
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
    if rate and len(unique) > 1:
        period = 1e9 / rate
        gaps = np.diff(unique)
        factor = thresholds.get("gap_factor_by_stream", {}).get(label, thresholds["gap_factor"])
        long = gaps > factor * period
        r.gap_drops = int(np.sum(np.rint(gaps[long] / period) - 1))
        expected = len(unique) + r.gap_drops
        fraction = r.gap_drops / max(expected, 1)
        # The eye tracker skips a sample now and then, never two in a row.
        skips_ok = thresholds.get("tracker_skips_ok", {}).get(label, 0)
        few_skips = (
            skips_ok > 0
            and r.gap_drops == np.sum(long)
            and r.gap_drops <= max(1, skips_ok * expected)
        )
        if fraction > thresholds["drop_fraction_fail"]:
            r.flag("FAIL", f"{r.gap_drops} samples missing ({fraction:.1%})")
        elif fraction > thresholds["drop_fraction_warn"] and not few_skips:
            r.flag("WARN", f"{r.gap_drops} samples missing ({fraction:.1%})")
        median = float(np.median(gaps))
        error = abs(median - period) / period
        if error > thresholds["rate_tolerance"]:
            r.flag(
                "WARN", f"median period {median * 1e-6:.2f} ms vs nominal {period * 1e-6:.2f} ms"
            )
    if label in counts:
        dropped, offered = counts[label]["frames_dropped"], counts[label]["frames_in"]
        r.native_dropped = dropped
        # Without a gap, the frames were lost at an end of the recording: a stop can cost a video
        # stream its last frame.
        at_an_end = s.is_video and rate and r.gap_drops == 0
        if dropped > (thresholds["video_edge_drops"] if at_an_end else 0):
            r.flag("WARN", f"core dropped {dropped} of {offered} offered samples")
    _check_validity(rec, label, r, thresholds)
    _check_lag(rec, label, r, thresholds)
    if label.startswith("time_"):
        _check_clock(rec, label, r, thresholds)
    if s.is_video:
        key = rec.table(label).get("image_key_frame_index")
        if key is not None and len(key) and int(key[0]) != 0:
            r.flag("FAIL", "first video record is not a keyframe")
        if key is not None:
            key = np.asarray(key)
            broken = int(np.sum((key[1:] != 0) & (key[1:] != key[:-1] + 1)))
            if broken:
                r.flag("FAIL", f"{broken} video records do not follow the one before")
        _check_pictures(rec, label, r, thresholds, every_frame)
    return r


def check(
    path: str | Path, thresholds: dict | None = None, every_frame: bool = False
) -> CheckResult:
    """`every_frame` decodes the whole video, not a sample of it."""
    thresholds = thresholds or load_thresholds()
    rec = Recording(path)
    messages = []
    status = "PASS"
    if rec.file_tags.get("device_type") != "MagicLeap2":
        messages.append("WARN: file tag device_type is not MagicLeap2")
        status = "WARN"
    counts = rec.final_counts()
    labels = [s.label for s in rec.streams if s.label != "stats"]
    if not labels:
        messages.append("FAIL: no streams")
        status = "FAIL"
    stats = rec.table("stats") if rec.has("stats") else {}
    clean = bool(np.any(stats.get("clean_stop", False)))
    if not clean:
        messages.append("FAIL: the recording was not stopped cleanly, so its end is missing")
        status = "FAIL"
    if not counts:
        messages.append("WARN: no drop counters")
        status = max(status, "WARN", key=LEVELS.index)
    times = [t for t in (_times(rec, lab) for lab in labels) if len(t)]
    span = (int(min(t.min() for t in times)), int(max(t.max() for t in times))) if times else None
    results = []
    for label in labels:
        res = check_stream(rec, label, thresholds, counts, span, every_frame)
        # Up to the clean stop every record is counted, so a file with another number lost some.
        written = counts.get(label, {}).get("frames_written")
        if clean and written is not None and written != res.samples:
            res.flag("FAIL", f"the file holds {res.samples} of the {written} samples written")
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
