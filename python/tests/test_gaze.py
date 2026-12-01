"""The gaze in the world has known answers, and gaps and bad samples give none."""

import numpy as np
import pytest

from ml2rec import Recording
from ml2rec.gaze import UnsupportedError, camera_model, gaze_in_video, gaze_in_world
from ml2rec.geometry import Pose, ProjectionFlag, multiply, rotate


@pytest.fixture
def rec(synthetic):
    return Recording(synthetic)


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


def test_gaze_in_world_turns_and_moves_with_the_head(rec):
    s = turning_head(rec)
    rays = gaze_in_world(rec)
    ok = rays.valid
    assert ok.sum() > 150
    angle = np.radians(90 * s[ok])
    ahead = np.stack([-np.sin(angle), 0 * angle, -np.cos(angle)], axis=1)
    np.testing.assert_allclose(rays.direction[ok], ahead, atol=1e-9)
    here = np.stack([s[ok], np.full(ok.sum(), 1.6), 0 * angle], axis=1)
    np.testing.assert_allclose(rays.origin_m[ok], here + 0.1 * ahead, atol=1e-7)
    np.testing.assert_array_equal(rays.t_ns, rec.times_ns("eye_gaze"))


def assert_one_missing(rays, before, i):
    assert list(np.flatnonzero(before.valid & ~rays.valid)) == [i]
    assert np.isnan(rays.direction[i]).all() and np.isnan(rays.origin_m[i]).all()


@pytest.mark.parametrize(("column", "value"), [("gaze_valid", False), ("gaze_confidence", 0)])
def test_a_bad_gaze_sample_has_no_ray(rec, column, value):
    before = gaze_in_world(rec)
    g = dict(rec.table("eye_gaze"))
    g[column] = g[column].copy()
    g[column][80] = value
    rec._tables["eye_gaze"] = g
    assert_one_missing(gaze_in_world(rec), before, 80)
    if column == "gaze_confidence":
        assert gaze_in_world(rec, min_confidence=0).valid[80]


def test_a_gap_in_the_head_poses_is_not_crossed(rec):
    before = gaze_in_world(rec)
    t = rec.times_ns("eye_gaze")
    h = rec.table("head_pose")
    missing = int(np.searchsorted(h["capture_timestamp_ns"], t[80]))
    rec._tables["head_pose"] = {k: np.delete(v, missing, axis=0) for k, v in h.items()}
    lost = before.valid & ~gaze_in_world(rec).valid
    assert lost[80] and lost.sum() <= 2
    assert gaze_in_world(rec, max_gap_ns=40_000_000).valid[80]


def test_an_untracked_head_pose_gives_no_ray(rec):
    h = dict(rec.table("head_pose"))
    h["xr_location_flags"] = np.full(len(h["xr_result"]), 3)
    rec._tables["head_pose"] = h
    assert not gaze_in_world(rec).valid.any()


@pytest.mark.parametrize(
    ("label", "columns", "message"),
    [
        ("head_pose", None, "head_pose, which was not recorded"),
        ("eye_gaze", None, "eye_gaze, which was not recorded"),
        ("head_pose", ["record_timestamp_s"], "head_pose, which has no samples"),
        ("eye_gaze", ["tracker_timestamp_ns", "gaze_valid"], "gaze_origin_in_head_m"),
    ],
)
def test_gaze_in_world_names_what_is_missing(rec, label, columns, message):
    if columns is None:
        rec.streams = [s for s in rec.streams if s.label != label]
    else:
        n = 0 if message.endswith("no samples") else None
        rec._tables[label] = {k: rec.table(label)[k][:n] for k in columns}
    with pytest.raises(UnsupportedError, match=message):
        gaze_in_world(rec)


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


@pytest.mark.parametrize("label", ["rgb_cv", "rgb_mr"])
@pytest.mark.parametrize("distance_m", [None, 2.5])
def test_gaze_in_video(rec, label, distance_m):
    """The head moves between the gaze samples and the frames, and the worlds differ."""
    out = gaze_in_video(rec, label, *projecting_head(rec, label), distance_m=distance_m)
    ok = out.flag == ProjectionFlag.OK
    assert ok.sum() > 80
    expected = expected_pixel(distance_m or FIXATION_M)
    # A direction halfway between two samples lies on the chord, 0.001 px from the arc.
    np.testing.assert_allclose(out.pixel[ok], np.tile(expected, (ok.sum(), 1)), atol=0.02)
    np.testing.assert_allclose(out.distance_m[ok], distance_m or FIXATION_M, atol=1e-6)
    np.testing.assert_array_equal(out.t_ns, rec.times_ns(label))
    assert out.distance_reliable[ok].all()


def test_the_link_is_read_from_the_recording(rec):
    world_head, mlworld_head = projecting_head(rec)
    expected = gaze_in_video(rec, "rgb_cv", world_head, mlworld_head)
    v = dict(rec.table("rgb_cv"))
    for name, pose in (("T_world_head", world_head), ("T_mlworld_head", mlworld_head)):
        v[f"{name}_txyz_m"], v[f"{name}_qxyzw"] = pose.txyz_m.copy(), pose.qxyzw.copy()
    v["T_mlworld_head_qxyzw"][20] = 0  # a pose that was not found
    rec._tables["rgb_cv"] = v
    out = gaze_in_video(rec, "rgb_cv")
    assert out.flag[20] == ProjectionFlag.NO_INPUT and np.isnan(out.pixel[20]).all()
    others = np.arange(90) != 20
    np.testing.assert_allclose(out.pixel[others], expected.pixel[others], atol=1e-6)


def test_a_far_vergence_distance_is_not_reliable(rec):
    link = projecting_head(rec)
    g = dict(rec.table("eye_gaze"))
    g["fixation_point_in_head_m"] = np.tile([0.0, 0, -1.2], (len(g["gaze_valid"]), 1))
    rec._tables["eye_gaze"] = g
    out = gaze_in_video(rec, "rgb_cv", *link)
    ok = out.flag == ProjectionFlag.OK
    assert ok.sum() > 80 and not out.distance_reliable.any()
    np.testing.assert_allclose(
        out.pixel[ok], np.tile(expected_pixel(1.1), (ok.sum(), 1)), atol=0.02
    )


def test_the_distance_is_interpolated_as_its_inverse(rec):
    link = projecting_head(rec)
    g = dict(rec.table("eye_gaze"))
    depth = np.where(np.arange(len(g["gaze_valid"])) % 2, 0.5, 50.0)
    g["fixation_point_in_head_m"] = np.stack([0 * depth, 0 * depth, -0.1 - depth], axis=1)
    rec._tables["eye_gaze"] = g
    d = gaze_in_video(rec, "rgb_cv", *link).distance_m
    t, at = rec.times_ns("eye_gaze"), rec.times_ns("rgb_cv")
    np.testing.assert_allclose(1 / d[20:30], np.interp(at[20:30], t, 1 / depth), atol=1e-6)


@pytest.mark.parametrize(
    ("label", "column", "value", "frames"),
    [
        ("rgb_cv", "pose_valid", False, [40]),
        ("rgb_cv", "intrinsics_valid", False, [40]),
        ("eye_gaze", "gaze_valid", False, None),
        ("eye_gaze", "fixation_valid", False, None),
    ],
)
def test_a_frame_without_its_input_has_no_point(rec, label, column, value, frames):
    link = projecting_head(rec)
    before = gaze_in_video(rec, "rgb_cv", *link)
    t = dict(rec.table(label))
    i = 40 if frames else int(np.searchsorted(rec.times_ns(label), before.t_ns[40]))
    t[column] = t[column].copy()
    t[column][i] = value
    rec._tables[label] = t
    out = gaze_in_video(rec, "rgb_cv", *link)
    lost = np.flatnonzero((before.flag == ProjectionFlag.OK) & (out.flag != ProjectionFlag.OK))
    assert 40 in lost and len(lost) <= 2
    assert np.isnan(out.pixel[lost]).all()
    assert set(out.flag[lost]) == {ProjectionFlag.NO_INPUT}


def test_a_recording_without_usable_gaze_has_no_points(rec):
    link = projecting_head(rec)
    g = dict(rec.table("eye_gaze"))
    g["gaze_confidence"] = np.zeros(len(g["gaze_valid"]), int)
    rec._tables["eye_gaze"] = g
    out = gaze_in_video(rec, "rgb_cv", *link)
    assert set(out.flag) == {ProjectionFlag.NO_INPUT} and np.isnan(out.pixel).all()


def test_gaze_outside_the_picture_is_nan(rec):
    world_head, mlworld_head = projecting_head(rec)
    turned = Pose(mlworld_head.txyz_m, multiply(mlworld_head.qxyzw, about_y(-60)))
    out = gaze_in_video(rec, "rgb_cv", world_head, turned)
    seen = out.flag != ProjectionFlag.NO_INPUT
    assert set(out.flag[seen]) <= {ProjectionFlag.OUTSIDE_IMAGE, ProjectionFlag.BEHIND}
    assert np.isnan(out.pixel).all()


def test_every_frame_has_its_own_intrinsics(rec):
    link = projecting_head(rec)
    before = gaze_in_video(rec, "rgb_cv", *link)
    v = dict(rec.table("rgb_cv"))
    shift = np.where(np.arange(90)[:, None] >= 50, [7, -3], 0)
    v["principal_point_px"] = v["principal_point_px"] + shift
    rec._tables["rgb_cv"] = v
    moved = gaze_in_video(rec, "rgb_cv", *link).pixel - before.pixel
    np.testing.assert_allclose(moved[10:50], 0, atol=1e-9)
    np.testing.assert_allclose(moved[50:85], np.tile([7, -3], (35, 1)), atol=1e-9)
    assert camera_model(rec, "rgb_cv", 60).principal_point_px == (328, 235)


def test_gaze_in_video_names_what_is_missing(rec):
    with pytest.raises(UnsupportedError, match="rgb_cv has no T_world_head"):
        gaze_in_video(rec, "rgb_cv")
    world_head, mlworld_head = projecting_head(rec)
    with pytest.raises(UnsupportedError, match="rgb_cv has no T_mlworld_head"):
        gaze_in_video(rec, "rgb_cv", world_head)
    with pytest.raises(ValueError, match="one pose per frame"):
        gaze_in_video(rec, "rgb_cv", world_head[:-1], mlworld_head)
    with pytest.raises(UnsupportedError, match="not a video stream"):
        gaze_in_video(rec, "head_pose", world_head, mlworld_head)
    with pytest.raises(UnsupportedError, match="rgb_front, which was not recorded"):
        gaze_in_video(rec, "rgb_front", world_head, mlworld_head)
    v = dict(rec.table("rgb_cv"))
    v["intrinsics_image_size_px"] = np.tile([1440.0, 1080], (90, 1))
    rec._tables["rgb_cv"] = v
    with pytest.raises(UnsupportedError, match="intrinsics of frame"):
        gaze_in_video(rec, "rgb_cv", world_head, mlworld_head)
    del v["T_mlworld_camera_txyz_m"]
    with pytest.raises(UnsupportedError, match="T_mlworld_camera_txyz_m in the stream rgb_cv"):
        gaze_in_video(rec, "rgb_cv", world_head, mlworld_head)
