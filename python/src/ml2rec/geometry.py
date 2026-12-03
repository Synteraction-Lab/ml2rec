"""Poses and the RGB camera's model.

Camera axes are those of the recorded poses: x right, y up, z backwards, so the camera looks along
-Z. Pixel (0, 0) is the centre of the top left pixel; x goes right and y down.
"""

from __future__ import annotations

import enum
from dataclasses import dataclass
from functools import cached_property

import numpy as np


def rotate(qxyzw: np.ndarray, v: np.ndarray) -> np.ndarray:
    """Vectors (..., 3) rotated by unit quaternions (..., 4)."""
    u, w = qxyzw[..., :3], qxyzw[..., 3:]
    return v + 2 * np.cross(u, np.cross(u, v) + w * v)


def multiply(a: np.ndarray, b: np.ndarray) -> np.ndarray:
    """The rotation that turns by quaternion b (xyzw), then by a."""
    av, aw, bv, bw = a[..., :3], a[..., 3:], b[..., :3], b[..., 3:]
    vector = aw * bv + bw * av + np.cross(av, bv)
    return np.concatenate([vector, aw * bw - np.sum(av * bv, axis=-1, keepdims=True)], axis=-1)


def conjugate(qxyzw: np.ndarray) -> np.ndarray:
    """The inverse of a unit quaternion."""
    return qxyzw * np.array([-1.0, -1.0, -1.0, 1.0])


@dataclass(frozen=True)
class Pose:
    """A transform T_a_b, which maps b into a, or an array of them.

    T_a_b @ T_b_c is T_a_c.
    """

    txyz_m: np.ndarray
    qxyzw: np.ndarray

    @classmethod
    def from_columns(cls, table: dict, name: str) -> Pose:
        """The poses in a table's columns `<name>_txyz_m` and `<name>_qxyzw`.

        A quaternion that is not a unit quaternion becomes NaN: poses that are not set are zeros.
        """
        t = np.array(table[f"{name}_txyz_m"], dtype=np.float64)
        q = np.array(table[f"{name}_qxyzw"], dtype=np.float64)
        norm = np.linalg.norm(q, axis=-1, keepdims=True)
        bad = ~(np.abs(norm[..., 0] - 1) < 0.01)
        q = np.divide(q, norm, out=np.full_like(q, np.nan), where=norm > 0)
        t[bad], q[bad] = np.nan, np.nan
        return cls(t, q)

    def __getitem__(self, index) -> Pose:
        return Pose(self.txyz_m[index], self.qxyzw[index])

    def __matmul__(self, other: Pose) -> Pose:
        return Pose(self.points(other.txyz_m), multiply(self.qxyzw, other.qxyzw))

    def inverse(self) -> Pose:
        """T_b_a."""
        q = conjugate(self.qxyzw)
        return Pose(-rotate(q, self.txyz_m), q)

    def points(self, p: np.ndarray) -> np.ndarray:
        """Points of b, in a."""
        return rotate(self.qxyzw, p) + self.txyz_m

    def directions(self, d: np.ndarray) -> np.ndarray:
        """Directions of b, in a."""
        return rotate(self.qxyzw, d)


class ProjectionFlag(enum.IntEnum):
    """Why a projection has no result."""

    OK = 0
    NO_INPUT = 1  # the input is not finite
    BEHIND = 2  # not in front of the camera
    NOT_INVERTIBLE = 3  # so far off the axis that the distortion model folds back
    OUTSIDE_IMAGE = 4


_NEWTON_STEPS = 30
_NEWTON_TOLERANCE = 1e-12


@dataclass(frozen=True)
class CameraModel:
    """A pinhole camera with radial-tangential distortion.

    The distortion is in Magic Leap's order, k1, k2, p1, p2, k3, which is also OpenCV's.
    """

    width: int
    height: int
    focal_length_px: tuple[float, float]
    principal_point_px: tuple[float, float]
    distortion: tuple[float, float, float, float, float]

    def project(self, points_m: np.ndarray) -> tuple[np.ndarray, np.ndarray]:
        """Pixels (n, 2) of points (n, 3) in camera axes, and a ProjectionFlag for each.

        A point that cannot be in the picture has NaN pixels; it is never clamped to the edge.
        """
        points = np.atleast_2d(np.asarray(points_m, dtype=np.float64))
        flags = np.zeros(len(points), np.uint8)
        depth = -points[:, 2]
        with np.errstate(divide="ignore", invalid="ignore"):
            xy = np.stack([points[:, 0], -points[:, 1]], axis=1) / depth[:, None]
            distorted, _ = self._distort(xy)
            invertible = self._invertible(xy)
        pixels = distorted * self.focal_length_px + self.principal_point_px
        flags[~self._inside(pixels)] = ProjectionFlag.OUTSIDE_IMAGE
        flags[~invertible] = ProjectionFlag.NOT_INVERTIBLE
        flags[~(depth > 0)] = ProjectionFlag.BEHIND
        flags[~np.isfinite(points).all(axis=1)] = ProjectionFlag.NO_INPUT
        pixels[flags != ProjectionFlag.OK] = np.nan
        return pixels, flags

    def unproject(self, pixels: np.ndarray) -> tuple[np.ndarray, np.ndarray]:
        """Unit directions (n, 3) in camera axes of pixels (n, 2), and a ProjectionFlag for each."""
        pixels = np.atleast_2d(np.asarray(pixels, dtype=np.float64))
        target = (pixels - self.principal_point_px) / self.focal_length_px
        xy = target.copy()
        with np.errstate(all="ignore"):
            for _ in range(_NEWTON_STEPS):
                distorted, jacobian = self._distort(xy)
                error = distorted - target
                (a, b), (c, d) = jacobian
                step = np.stack(
                    [d * error[:, 0] - b * error[:, 1], a * error[:, 1] - c * error[:, 0]], axis=1
                )
                xy = xy - step / (a * d - b * c)[:, None]
            distorted, _ = self._distort(xy)
            converged = np.all(np.abs(distorted - target) < _NEWTON_TOLERANCE, axis=1)
            invertible = converged & self._invertible(xy)
        directions = np.stack([xy[:, 0], -xy[:, 1], -np.ones(len(xy))], axis=1)
        directions /= np.linalg.norm(directions, axis=1, keepdims=True)
        flags = np.zeros(len(pixels), np.uint8)
        flags[~invertible] = ProjectionFlag.NOT_INVERTIBLE
        flags[~self._inside(pixels)] = ProjectionFlag.OUTSIDE_IMAGE
        flags[~np.isfinite(pixels).all(axis=1)] = ProjectionFlag.NO_INPUT
        directions[flags != ProjectionFlag.OK] = np.nan
        return directions, flags

    def _distort(self, xy: np.ndarray):
        """Normalised image coordinates (y down) after distortion, and the 2x2 derivative."""
        k1, k2, p1, p2, k3 = self.distortion
        x, y = xy[:, 0], xy[:, 1]
        r2 = x * x + y * y
        radial = 1 + r2 * (k1 + r2 * (k2 + r2 * k3))
        slope = 2 * (k1 + r2 * (2 * k2 + r2 * 3 * k3))  # d radial / d x, over x
        out = np.stack(
            [
                x * radial + 2 * p1 * x * y + p2 * (r2 + 2 * x * x),
                y * radial + p1 * (r2 + 2 * y * y) + 2 * p2 * x * y,
            ],
            axis=1,
        )
        cross = x * y * slope + 2 * p1 * x + 2 * p2 * y
        dx = radial + x * x * slope + 2 * p1 * y + 6 * p2 * x
        dy = radial + y * y * slope + 6 * p1 * y + 2 * p2 * x
        return out, ((dx, cross), (cross, dy))

    def _invertible(self, xy: np.ndarray) -> np.ndarray:
        """Whether the model maps no point nearer the axis to the same place."""
        _, ((a, b), (c, d)) = self._distort(xy)
        return (np.sum(xy * xy, axis=1) < self._fold_r2) & (a * d - b * c > 0)

    @cached_property
    def _fold_r2(self) -> float:
        """The squared radius from which on the radial distortion folds back."""
        k1, k2, _, _, k3 = self.distortion
        roots = np.roots([7 * k3, 5 * k2, 3 * k1, 1])
        real = roots.real[(np.abs(roots.imag) < 1e-9) & (roots.real > 0)]
        return float(real.min()) if len(real) else np.inf

    def _inside(self, pixels: np.ndarray) -> np.ndarray:
        return np.all(
            (pixels >= -0.5) & (pixels < np.array([self.width, self.height]) - 0.5), axis=1
        )
