"""Time queries with projectaria_tools' semantics."""

from __future__ import annotations

import enum

import numpy as np


class TimeQuery(enum.Enum):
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

    Interpolates between bracketing pairs and extrapolates with the nearest pair's offset.
    """
    src = np.asarray(src_ns, dtype=np.float64)
    dst = np.asarray(dst_ns, dtype=np.float64)
    t = np.asarray(t_ns, dtype=np.float64)
    if len(src) == 0:
        raise ValueError("no time pairs")
    if len(src) == 1:
        return (t + (dst[0] - src[0])).astype(np.int64)
    out = np.interp(t, src, dst)
    lo, hi = t < src[0], t > src[-1]
    out[lo] = t[lo] + (dst[0] - src[0])
    out[hi] = t[hi] + (dst[-1] - src[-1])
    return np.rint(out).astype(np.int64)
