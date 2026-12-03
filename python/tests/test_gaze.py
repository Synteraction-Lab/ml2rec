"""The gaze in the world has known answers, and gaps and bad samples give none."""

import copy

import numpy as np
import pytest
from conftest import without_world_changes
from synthetic_gaze import (
    FIXATION_M,
    HEAD_CAMERA,
    about_y,
    expected_pixel,
    projecting_head,
    record_link,
    repeated,
    turning_head,
)

from ml2rec import Recording
from ml2rec import gaze as gaze_module
from ml2rec.gaze import (
    UnsupportedError,
    camera_in_world,
    camera_model,
    gaze_in_video,
    gaze_in_world,
)
from ml2rec.geometry import Pose, ProjectionFlag, multiply
from ml2rec.world import world_change_bands_ns


@pytest.fixture
def rec(synthetic):
    return without_world_changes(Recording(synthetic))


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
    record_link(rec, world_head, mlworld_head)
    rec.table("rgb_cv")["T_mlworld_head_qxyzw"][20] = 0  # a pose that was not found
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
    with pytest.raises(UnsupportedError, match="registry has no output gaze_point_in_head_pose"):
        gaze_in_video(rec, "head_pose", world_head, mlworld_head)
    with pytest.raises(UnsupportedError, match="registry has no output gaze_point_in_rgb_front"):
        gaze_in_video(rec, "rgb_front", world_head, mlworld_head)
    v = dict(rec.table("rgb_cv"))
    v["intrinsics_image_size_px"] = np.tile([1440.0, 1080], (90, 1))
    rec._tables["rgb_cv"] = v
    with pytest.raises(UnsupportedError, match="intrinsics of frame"):
        gaze_in_video(rec, "rgb_cv", world_head, mlworld_head)
    del v["T_mlworld_camera_txyz_m"]
    with pytest.raises(UnsupportedError, match="T_mlworld_camera_txyz_m in the stream rgb_cv"):
        gaze_in_video(rec, "rgb_cv", world_head, mlworld_head)


@pytest.mark.parametrize("output", ["gaze_ray_in_world", "gaze_point_in_rgb_cv"])
def test_an_output_needs_what_the_registry_says(rec, monkeypatch, output):
    registry = copy.deepcopy(gaze_module.load_registry())
    registry["outputs"][output]["needs"].append("lidar")
    monkeypatch.setattr(gaze_module, "load_registry", lambda: registry)
    world_head, mlworld_head = projecting_head(rec)
    with pytest.raises(UnsupportedError, match="needs the stream lidar, which was not recorded"):
        if output == "gaze_ray_in_world":
            gaze_in_world(rec)
        else:
            gaze_in_video(rec, "rgb_cv", world_head, mlworld_head)


def test_the_camera_in_world(rec):
    world_head, mlworld_head = projecting_head(rec)
    record_link(rec, world_head, mlworld_head)
    rec.table("rgb_cv")["pose_valid"][30] = False
    camera = camera_in_world(rec, "rgb_cv")
    expected = world_head @ repeated(HEAD_CAMERA, 90)
    others = np.arange(90) != 30
    np.testing.assert_allclose(camera.txyz_m[others], expected.txyz_m[others], atol=1e-9)
    np.testing.assert_allclose(camera.qxyzw[others], expected.qxyzw[others], atol=1e-9)
    assert np.isnan(camera.txyz_m[30]).all() and np.isnan(camera.qxyzw[30]).all()
    with pytest.raises(
        UnsupportedError, match="camera of rgb_mr in world needs .* no T_world_head"
    ):
        camera_in_world(rec, "rgb_mr")


def test_no_gaze_point_is_mixed_from_two_worlds(synthetic):
    """The synthetic recording's change of `world`: the frames around it get no gaze point."""
    rec = Recording(synthetic)
    out = gaze_in_video(rec, "rgb_cv", *projecting_head(rec, "rgb_cv"), distance_m=2.5)
    ((start, end),) = world_change_bands_ns(rec)
    t = rec.times_ns("rgb_cv")
    near = (t >= start - 50_000_000) & (t <= end + 50_000_000)
    assert near.any() and (out.flag[near] == ProjectionFlag.NO_INPUT).any()
    far = ~near & (t > rec.times_ns("eye_gaze")[0] + 100_000_000)
    assert (out.flag[far] == ProjectionFlag.OK).mean() > 0.9
