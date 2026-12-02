"""Time queries with projectaria_tools' semantics, and the clocks times can be given in."""

from __future__ import annotations

import enum

import numpy as np


class TimeDomain(enum.Enum):
    """A clock. The value names the stream that links it to the recording's own clock."""

    MONOTONIC = "MONOTONIC"  # CLOCK_MONOTONIC on the headset, the recording's own clock
    BOOTTIME = "BOOTTIME"
    UTC = "REALTIME"
    XR = "XR_TIME"
    UNITY = "UNITY_REALTIME"  # Time.realtimeSinceStartupAsDouble


class TimeQuery(enum.Enum):
    """Which sample a time asks for."""

    BEFORE = "before"  # the last sample at or before t
    AFTER = "after"  # the first sample at or after t
    CLOSEST = "closest"


def index_at(times_ns: np.ndarray, t_ns: int, query: TimeQuery = TimeQuery.CLOSEST) -> int:
    """Index of the sample matching `t_ns`, or -1 when there is none (as projectaria_tools)."""
    n = len(times_ns)
    if n == 0:
        return -1
    if query is TimeQuery.BEFORE:
        i = int(np.searchsorted(times_ns, t_ns, side="right")) - 1
        return i if i >= 0 else -1
    if query is TimeQuery.AFTER:
        i = int(np.searchsorted(times_ns, t_ns, side="left"))
        return i if i < n else -1
    i = int(np.searchsorted(times_ns, t_ns, side="left"))
    if i == 0:
        return 0
    if i == n:
        return n - 1
    return i if times_ns[i] - t_ns < t_ns - times_ns[i - 1] else i - 1


def interpolate_pairs(src_ns: np.ndarray, dst_ns: np.ndarray, t_ns: np.ndarray) -> np.ndarray:
    """Maps times from one clock to another through recorded time pairs.

    Interpolates between bracketing pairs and extrapolates with the nearest pair's offset. If the
    source clock was set back during the recording (UTC can be), a time it showed twice, or skipped,
    has no single answer: that raises ValueError.
    """
    src = np.asarray(src_ns, dtype=np.int64)
    dst = np.asarray(dst_ns, dtype=np.int64)
    t = np.asarray(t_ns, dtype=np.int64)
    if len(src) == 0:
        raise ValueError("no time pairs")
    if np.all(np.diff(src) > 0):
        return _interpolate(src, dst, t)
    runs = np.split(np.arange(len(src)), np.flatnonzero(np.diff(src) <= 0) + 1)
    run_of_pair = np.repeat(np.arange(len(runs)), [len(run) for run in runs])
    which, count = np.full(len(t), -1), np.zeros(len(t), int)
    for k, run in enumerate(runs):
        inside = (t >= src[run[0]]) & (t <= src[run[-1]])
        which[inside], count = k, count + inside
    which[t < src.min()] = run_of_pair[np.argmin(src)]
    which[t > src.max()] = run_of_pair[np.argmax(src)]
    bad = (which < 0) | (count > 1)
    if np.any(bad):
        raise ValueError(
            f"{np.sum(bad)} times, the first {t[bad][0]} ns, cannot be converted: the clock they "
            "are on was set back during the recording, and showed them twice or never"
        )
    out = np.empty(len(t), np.int64)
    for k, run in enumerate(runs):
        out[which == k] = _interpolate(src[run], dst[run], t[which == k])
    return out


def _interpolate(src: np.ndarray, dst: np.ndarray, t: np.ndarray) -> np.ndarray:
    # A float holds UTC in nanoseconds only to 256 ns, so it only ever holds differences.
    offset = dst - src
    change = np.interp(t - src[0], src - src[0], offset - offset[0])
    return t + offset[0] + np.rint(change).astype(np.int64)
