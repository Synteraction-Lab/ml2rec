"""The gaze in the world has known answers, and gaps and bad samples give none."""

import numpy as np
import pytest

from ml2rec import Recording
from ml2rec.gaze import UnsupportedError, gaze_in_world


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
