"""`world`, its changes and the app space's link to it, as the core records them."""

import numpy as np
import pytest
from synthetic_gaze import about_y
from test_check import keep, result, with_table

from ml2rec import Recording
from ml2rec.check import check
from ml2rec.geometry import Pose
from ml2rec.world import (
    APP_SPACE,
    CHANGE,
    WORLD,
    app_space_in_world,
    unity_to_world,
    world_changes,
    world_type,
)


@pytest.fixture
def rec(synthetic):
    return Recording(synthetic)


def test_the_synthetic_recording_says_what_world_is(rec):
    t = rec.table("world_space")
    assert list(t["kind"]) == [WORLD, APP_SPACE, CHANGE, APP_SPACE]
    assert world_type(rec) == "UNBOUNDED"
    changes = world_changes(rec)
    assert len(changes.t_ns) == 1
    # The fake runtime's change takes effect as it is polled.
    assert changes.change_t_ns[0] == changes.t_ns[0]
    np.testing.assert_allclose(changes.T_newworld_oldworld.txyz_m, [[0, 0, 0]], atol=1e-7)
    np.testing.assert_allclose(changes.T_newworld_oldworld.qxyzw, [[0, 0, 0, 1]], atol=1e-7)


def test_a_link_holds_until_the_next_record(rec):
    t = rec.table("world_space")["capture_timestamp_ns"]
    at = np.array([t[0] - 1, t[1], t[2] - 1, t[2], t[3] - 1, t[3], t[3] + 10**9])
    link = app_space_in_world(rec, at)
    known = np.isfinite(link.txyz_m).all(axis=1)
    assert list(known) == [False, True, True, False, False, True, True]
    np.testing.assert_allclose(link.qxyzw[known], np.tile([0, 0, 0, 1.0], (4, 1)), atol=1e-7)


def test_a_link_recorded_as_unknown_ends_the_one_before(rec, monkeypatch):
    t = rec.table("world_space")["capture_timestamp_ns"]

    def edit(table):
        table = dict(table)
        last = np.arange(len(table["kind"])) == len(table["kind"]) - 1
        for key in ("T_world_app_txyz_m", "T_world_app_qxyzw"):
            table[key] = np.where(last[:, None], np.nan, table[key])
        return table

    with_table(monkeypatch, "world_space", edit)
    link = app_space_in_world(Recording(rec.path), np.array([t[1], t[3], t[3] + 10**9]))
    assert list(np.isfinite(link.txyz_m).all(axis=1)) == [True, False, False]


def a_link(monkeypatch, link: Pose, at_ns: int):
    """The recording's links, all replaced by one."""

    def edit(t):
        t = dict(t)
        rows = np.asarray(t["kind"]) == APP_SPACE
        t["T_world_app_txyz_m"] = np.where(rows[:, None], link.txyz_m, t["T_world_app_txyz_m"])
        t["T_world_app_qxyzw"] = np.where(rows[:, None], link.qxyzw, t["T_world_app_qxyzw"])
        return keep(t, (np.asarray(t["kind"]) != APP_SPACE) | (t["capture_timestamp_ns"] < at_ns))

    with_table(monkeypatch, "world_space", edit)


def test_positions_logged_in_unity_are_put_in_world(synthetic, monkeypatch):
    t = Recording(synthetic).table("world_space")["capture_timestamp_ns"]
    a_link(monkeypatch, Pose(np.array([1.0, 0, -2]), about_y(90)), t[2])
    rec = Recording(synthetic)
    # Unity's (1, 2, 3) is OpenXR's (1, 2, -3); a quarter turn left takes it to (-3, 2, -1).
    out = unity_to_world(rec, np.array([[1.0, 2, 3], [1.0, 2, 3]]), [t[1], t[2] + 1])
    np.testing.assert_allclose(out[0], [-2.0, 2, -3], atol=1e-6)
    assert np.isnan(out[1]).all()


def world_records(monkeypatch, edit_row):
    def edit(t):
        t = dict(t)
        t["world_space_type"] = list(t["world_space_type"])
        edit_row(t)
        return t

    with_table(monkeypatch, "world_space", edit)


def test_a_local_world_warns(synthetic, monkeypatch):
    world_records(monkeypatch, lambda t: t["world_space_type"].__setitem__(0, "LOCAL"))
    r = result(synthetic, "world_space")
    assert r.status == "WARN"
    assert any("`world` is LOCAL" in m for m in r.messages)


def test_poses_without_their_space_fail(synthetic, monkeypatch):
    with_table(monkeypatch, "world_space", lambda t: keep(t, np.asarray(t["kind"]) != WORLD))
    r = {s.label: s for s in check(synthetic).streams}["world_space"]
    assert r.status == "FAIL"
    assert any("does not say which space `world` is" in m for m in r.messages)


def test_the_changes_of_world_are_listed(synthetic):
    r = result(synthetic, "world_space")
    assert r.status == "PASS"
    assert any("`world` changed 1 times" in m for m in r.messages)


def test_an_app_space_never_located_warns(synthetic, monkeypatch):
    with_table(monkeypatch, "world_space", lambda t: keep(t, np.asarray(t["kind"]) != APP_SPACE))
    r = result(synthetic, "world_space")
    assert any("never located" in m for m in r.messages)
