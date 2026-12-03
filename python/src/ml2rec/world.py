"""`world`, the OpenXR space of a recording's poses, and where the app's own space lies in it.

`world` is an OpenXR reference space the core makes itself: UNBOUNDED if the runtime offers it, else
LOCAL. The `world_space` stream says which, records every change of it the runtime announced (a
recentre), and links the app's own space to it whenever that may have moved. Unity's tracking space
is the app's space, in Unity's axes; with the link, positions an app logged in it can be put in
`world`.
"""

from __future__ import annotations

from dataclasses import dataclass

import numpy as np

from .geometry import Pose
from .reader import Recording

LABEL = "world_space"
# `kind` (docs/format.md).
WORLD, CHANGE, APP_SPACE = 0, 1, 2


@dataclass
class WorldChanges:
    """The changes of `world` in a recording."""

    t_ns: np.ndarray  # when the app polled each
    change_t_ns: np.ndarray  # from when the runtime's poses follow it; 0 if unknown
    T_newworld_oldworld: Pose  # NaN where the runtime did not say


def world_type(rec: Recording) -> str | None:
    """The kind of space `world` is, UNBOUNDED or LOCAL, as the recording last says; None if it
    says nothing."""
    t = _table(rec)
    kinds = np.asarray(t.get("kind", []))
    said = [t["world_space_type"][i] for i in np.flatnonzero(kinds == WORLD)]
    return said[-1] if said else None


def world_changes(rec: Recording) -> WorldChanges:
    """Every change of `world` the runtime announced, such as a recentre; empty without one."""
    t = _table(rec)
    k = np.flatnonzero(np.asarray(t.get("kind", []), np.int64) == CHANGE)
    if not len(k):
        none = np.zeros(0, np.int64)
        return WorldChanges(none, none, Pose(np.zeros((0, 3)), np.zeros((0, 4))))
    pose = Pose.from_columns({key: np.asarray(t[key])[k] for key in t}, "T_newworld_oldworld")
    return WorldChanges(
        np.asarray(t["capture_timestamp_ns"])[k], np.asarray(t["change_timestamp_ns"])[k], pose
    )


# How long after its time a head pose is located when the recording does not say.
DEFAULT_QUERY_DELAY_NS = 100_000_000


def world_change_bands_ns(rec: Recording) -> np.ndarray:
    """Around each change of `world`, when a pose may be in either: (start, end) rows, in ns.

    From the change, or its poll if that came first, less the head pose's query delay (a pose of
    an earlier time may be located after the change), to the later of the two.
    """
    changes = world_changes(rec)
    if not len(changes.t_ns):
        return np.zeros((0, 2), np.int64)
    delay_s = rec.configuration("head_pose").get("query_delay_s") if rec.has("head_pose") else None
    delay = int(delay_s * 1e9) if delay_s else DEFAULT_QUERY_DELAY_NS
    when = np.where(changes.change_t_ns > 0, changes.change_t_ns, changes.t_ns)
    start = np.minimum(when, changes.t_ns) - delay
    end = np.maximum(when, changes.t_ns)
    return np.stack([start, end], axis=1).astype(np.int64)


def crosses_world_change(rec: Recording, sample_t_ns, at_ns) -> np.ndarray:
    """For each time, whether the samples around it, the last at or before it and the first at or
    after it, may be in different `world`s: then nothing between them is known."""
    at = np.atleast_1d(np.asarray(at_ns, np.int64))
    bands = world_change_bands_ns(rec)
    t = np.sort(np.asarray(sample_t_ns, np.int64))
    crossed = np.zeros(len(at), bool)
    if not len(bands) or not len(t):
        return crossed
    i = np.searchsorted(t, at, side="right") - 1
    j = np.searchsorted(t, at, side="left")
    lo = np.where(i >= 0, t[np.clip(i, 0, len(t) - 1)], at)
    hi = np.where(j < len(t), t[np.clip(j, 0, len(t) - 1)], at)
    for start, end in bands:
        crossed |= (lo <= end) & (hi >= start)
    return crossed


def app_space_in_world(rec: Recording, t_ns) -> Pose:
    """T_world_app at each time: the link found last before it.

    NaN before the first link, and from a change of `world` (or a new OpenXR session), or a link
    recorded as unknown, until the next link: the old one no longer holds then.
    """
    at = np.atleast_1d(np.asarray(t_ns, np.int64))
    t = _table(rec)
    kinds = np.asarray(t.get("kind", []), np.int64)
    times = np.asarray(t.get("capture_timestamp_ns", []), np.int64)
    out = Pose(np.full((len(at), 3), np.nan), np.full((len(at), 4), np.nan))
    links = np.flatnonzero(kinds == APP_SPACE)
    if not len(links):
        return out
    pose = Pose.from_columns({key: np.asarray(t[key])[links] for key in t}, "T_world_app")
    i = np.searchsorted(times[links], at, side="right") - 1
    ends = times[kinds != APP_SPACE]  # a change or a new `world` ends the link before it
    found = i >= 0
    since = np.where(found, times[links][np.maximum(i, 0)], 0)
    stale = np.searchsorted(ends, at, side="right") > np.searchsorted(ends, since, side="right")
    ok = found & ~stale
    out.txyz_m[ok], out.qxyzw[ok] = pose.txyz_m[i[ok]], pose.qxyzw[i[ok]]
    return out


def unity_to_world(rec: Recording, positions_unity_m, t_ns) -> np.ndarray:
    """Positions an app logged in Unity's tracking space (Unity's axes), in `world`, at their times.

    Unity's world coordinates need the XR Origin's transform first, which is not recorded. NaN
    where the link is not known (see `app_space_in_world`).
    """
    p = np.asarray(positions_unity_m, np.float64) * np.array([1.0, 1.0, -1.0])
    return app_space_in_world(rec, t_ns).points(p)


def _table(rec: Recording) -> dict:
    return rec.table(LABEL) if rec.has(LABEL) else {}
