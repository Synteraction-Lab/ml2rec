"""Outputs computed from the gaze: rays in the world, and the point looked at in the video."""

from __future__ import annotations

from dataclasses import dataclass

import numpy as np

from .geometry import Pose
from .reader import Recording
from .sync import resample

# eye_gaze confidence: 0 low, 1 medium, 2 high. An unworn headset reports valid gaze, always low.
DEFAULT_MIN_CONFIDENCE = 1


class UnsupportedError(ValueError):
    """The recording lacks what an output needs. The message names it."""


def _require(rec: Recording, output: str, label: str, *columns: str) -> None:
    if not rec.has(label):
        raise UnsupportedError(f"{output} needs the stream {label}, which was not recorded")
    if len(rec.times_ns(label)) == 0:
        raise UnsupportedError(f"{output} needs the stream {label}, which has no samples")
    missing = [c for c in columns if c not in rec.samples(label)]
    if missing:
        raise UnsupportedError(f"{output} needs {', '.join(missing)} in the stream {label}")


@dataclass(frozen=True)
class GazeRays:
    """Gaze rays in `world`, one per gaze sample. Those that are not valid are NaN."""

    t_ns: np.ndarray
    origin_m: np.ndarray
    direction: np.ndarray
    valid: np.ndarray


def gaze_in_world(
    rec: Recording,
    min_confidence: int = DEFAULT_MIN_CONFIDENCE,
    max_gap_ns: int | None = None,
) -> GazeRays:
    """The combined gaze placed in `world` with the head pose at each gaze sample's time.

    The head pose is interpolated, never across a gap (`max_gap_ns`, by default 1.5 periods).
    """
    output = "gaze in world"
    _require(rec, output, "eye_gaze", "gaze_origin_in_head_m", "gaze_direction_in_head")
    _require(rec, output, "head_pose", "T_world_head_txyz_m", "T_world_head_qxyzw")
    g = rec.table("eye_gaze")
    t = rec.times_ns("eye_gaze")
    at = resample(rec, "head_pose", "T_world_head_txyz_m", t, max_gap_ns)
    turn = resample(rec, "head_pose", "T_world_head_qxyzw", t, max_gap_ns)
    T_world_head = Pose(at.values, turn.values)
    valid = at.valid & turn.valid & g["gaze_valid"] & (g["gaze_confidence"] >= min_confidence)
    origin = T_world_head.points(g["gaze_origin_in_head_m"])
    direction = T_world_head.directions(g["gaze_direction_in_head"])
    origin[~valid], direction[~valid] = np.nan, np.nan
    return GazeRays(t, origin, direction, valid)
