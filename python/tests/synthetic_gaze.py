"""Gives the synthetic recording a moving head, a gaze and a camera with known answers."""

import numpy as np

from ml2rec.geometry import Pose, rotate


def about_y(deg):
    half = np.radians(np.asarray(deg, float)) / 2
    return np.stack([0 * half, np.sin(half), 0 * half, np.cos(half)], axis=-1)


def turning_head(rec, deg_per_s=90.0):
    """A head that turns left about y and walks along x at 1 m/s, looking straight ahead."""
    h, g = dict(rec.table("head_pose")), dict(rec.table("eye_gaze"))
    n, m = len(h["xr_result"]), len(g["gaze_valid"])
    s = (h["capture_timestamp_ns"] - h["capture_timestamp_ns"][0]) * 1e-9
    h["T_world_head_txyz_m"] = np.stack([s, np.full(n, 1.6), 0 * s], axis=1)
    h["T_world_head_qxyzw"] = about_y(deg_per_s * s)
    h["xr_location_flags"] = np.full(n, 15)
    g["gaze_valid"], g["gaze_confidence"] = np.ones(m, bool), np.full(m, 2)
    g["gaze_origin_in_head_m"] = np.tile([0.0, 0, -0.1], (m, 1))
    g["gaze_direction_in_head"] = np.tile([0.0, 0, -1], (m, 1))
    rec._tables.update(head_pose=h, eye_gaze=g)
    return (g["tracker_timestamp_ns"] - h["capture_timestamp_ns"][0]) * 1e-9


LINK = Pose(np.array([3.0, -0.5, 2]), about_y(35))  # T_world_mlworld
HEAD_CAMERA = Pose(np.array([0.02, 0.03, -0.04]), about_y(-5))
FIXATION_M = 0.8


def repeated(pose, n):
    return Pose(np.tile(pose.txyz_m, (n, 1)), np.tile(pose.qxyzw, (n, 1)))


def projecting_head(rec, label="rgb_cv"):
    """A turning, walking head with a camera. Returns the head in both worlds for each frame."""
    turning_head(rec)
    h, v = rec.table("head_pose"), dict(rec.table(label))
    n = len(v["capture_timestamp_ns"])
    s = (v["capture_timestamp_ns"] - h["capture_timestamp_ns"][0]) * 1e-9
    world_head = Pose(np.stack([s, np.full(n, 1.6), 0 * s], axis=1), about_y(90 * s))
    mlworld_head = repeated(LINK, n).inverse() @ world_head
    camera = mlworld_head @ repeated(HEAD_CAMERA, n)
    v["T_mlworld_camera_txyz_m"], v["T_mlworld_camera_qxyzw"] = camera.txyz_m, camera.qxyzw
    v["pose_valid"] = v["intrinsics_valid"] = np.ones(n, bool)
    v["intrinsics_image_size_px"] = np.tile([640.0, 480], (n, 1))
    v["focal_length_px"] = np.tile([500.0, 510], (n, 1))
    v["principal_point_px"] = np.tile([321.0, 238], (n, 1))
    v["distortion_k1_k2_p1_p2_k3"] = np.tile([0.1, -0.4, 1e-3, 2e-3, 0.4], (n, 1))
    g = dict(rec.table("eye_gaze"))
    m = len(g["gaze_valid"])
    g["fixation_valid"] = np.ones(m, bool)
    g["fixation_point_in_head_m"] = np.tile([0.0, 0, -0.1 - FIXATION_M], (m, 1))
    rec._tables.update({label: v, "eye_gaze": g})
    return world_head, mlworld_head


def expected_pixel(distance_m):
    """The gaze runs along the head's -Z from 0.1 m before it; the camera is turned and shifted."""
    in_camera = rotate(about_y(5), np.array([0, 0, -0.1 - distance_m]) - HEAD_CAMERA.txyz_m)
    x, y = in_camera[0] / -in_camera[2], -in_camera[1] / -in_camera[2]
    r2 = x * x + y * y
    radial = 1 + 0.1 * r2 - 0.4 * r2**2 + 0.4 * r2**3
    xd = x * radial + 2e-3 * x * y + 2e-3 * (r2 + 2 * x * x)
    yd = y * radial + 1e-3 * (r2 + 2 * y * y) + 4e-3 * x * y
    return [500 * xd + 321, 510 * yd + 238]


def record_link(rec, world_head, mlworld_head, label="rgb_cv"):
    """Puts the head's poses in both worlds into the recording, as `projecting_head` gives them."""
    v = dict(rec.table(label))
    for name, pose in (("T_world_head", world_head), ("T_mlworld_head", mlworld_head)):
        v[f"{name}_txyz_m"], v[f"{name}_qxyzw"] = pose.txyz_m.copy(), pose.qxyzw.copy()
    rec._tables[label] = v
