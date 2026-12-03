"""What happened to a recording as a whole: the app's pauses, the headset taken off.

Streams may have no samples in a gap: while the app is paused or out of focus, the streams of its
main thread stop, and the cameras can be lost. While the headset is off the head it stays awake and
every stream goes on, but the eye tracker gives no usable gaze, and may give no gaze at all.
"""

from __future__ import annotations

from collections.abc import Iterable
from dataclasses import dataclass

import numpy as np

from .events import states
from .reader import Recording

# headset_fit in the calibration stream (docs/format.md).
NOT_WORN = 1


@dataclass(frozen=True)
class Interval:
    """A time span of the recording, on its clock."""

    begin_ns: int
    end_ns: int
    what: str
    """`pause`, `focus_lost` or `not_worn`; `sleep` between the files of a `Session`."""

    @property
    def duration_s(self) -> float:
        """Its length in seconds."""
        return (self.end_ns - self.begin_ns) * 1e-9


def _end_ns(rec: Recording) -> int:
    span = rec.span_ns
    return span[1] if span else 0


def app_gaps(rec: Recording) -> list[Interval]:
    """The times the app was paused or out of focus, in the order they began.

    From the app's `pause` and `resume`, `focus_lost` and `focus_gained` events; one still open when
    the recording ended lasts to its end.
    """
    ends = {"resume": "pause", "focus_gained": "focus_lost"}
    out, began = [], {}
    for state in states(rec):
        if state.name in ends.values():
            began.setdefault(state.name, state.t_ns)
        elif ends.get(state.name) in began:
            what = ends[state.name]
            out.append(Interval(began.pop(what), state.t_ns, what))
    out += [Interval(t, max(t, _end_ns(rec)), what) for what, t in began.items()]
    return sorted(out, key=lambda i: i.begin_ns)


def not_worn(rec: Recording) -> list[Interval]:
    """The times the headset said it was not on the head.

    From the calibration stream, which records each change of the fit; one still open when the
    recording ended lasts to its end.
    """
    if not rec.has("calibration") or rec.count("calibration") == 0:
        return []
    t = rec.table("calibration")
    times, fit = t["capture_timestamp_ns"], np.asarray(t["headset_fit"])
    out, begin = [], None
    for time, value in zip(times, fit, strict=True):
        if value == NOT_WORN and begin is None:
            begin = int(time)
        elif value != NOT_WORN and begin is not None:
            out.append(Interval(begin, int(time), "not_worn"))
            begin = None
    if begin is not None:
        out.append(Interval(begin, max(begin, _end_ns(rec)), "not_worn"))
    return out


def merged(intervals: Iterable[Interval]) -> np.ndarray:
    """The time the intervals cover, as sorted rows of (begin, end) that do not overlap."""
    rows = sorted((i.begin_ns, i.end_ns) for i in intervals)
    out: list[list[int]] = []
    for begin, end in rows:
        if out and begin <= out[-1][1]:
            out[-1][1] = max(out[-1][1], end)
        else:
            out.append([begin, end])
    return np.asarray(out, np.int64).reshape(-1, 2)


def covered_ns(begin: np.ndarray, end: np.ndarray, cover: np.ndarray) -> np.ndarray:
    """For each time span from begin to end, how much of it `cover` (from `merged`) covers."""
    begin, end = np.atleast_1d(begin), np.atleast_1d(end)
    out = np.zeros(len(begin), np.int64)
    for a, b in cover:
        out += np.clip(np.minimum(end, b) - np.maximum(begin, a), 0, None)
    return out


def inside(times: np.ndarray, cover: np.ndarray) -> np.ndarray:
    """Whether each time lies in what `cover` (from `merged`) covers."""
    times = np.asarray(times)
    out = np.zeros(len(times), bool)
    for a, b in cover:
        out |= (times >= a) & (times < b)
    return out
