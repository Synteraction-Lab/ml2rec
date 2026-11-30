import numpy as np

from ml2rec.reader import Recording
from ml2rec.timequery import TimeQuery, index_at, interpolate_pairs

T = np.array([10, 20, 30])


def test_before_after_closest():
    assert index_at(T, 25, TimeQuery.BEFORE) == 1
    assert index_at(T, 25, TimeQuery.AFTER) == 2
    assert index_at(T, 24, TimeQuery.CLOSEST) == 1
    assert index_at(T, 26, TimeQuery.CLOSEST) == 2


def test_edges_match_projectaria_tools():
    assert index_at(T, 5, TimeQuery.BEFORE) == -1
    assert index_at(T, 35, TimeQuery.AFTER) == -1
    assert index_at(T, 5, TimeQuery.CLOSEST) == 0
    assert index_at(T, 35, TimeQuery.CLOSEST) == 2
    assert index_at(T, 20, TimeQuery.BEFORE) == 1
    assert index_at(T, 20, TimeQuery.AFTER) == 1


def test_interpolate_pairs_extrapolates_with_edge_offset():
    src = np.array([0, 1000])
    dst = np.array([5000, 6002])
    out = interpolate_pairs(src, dst, np.array([-10, 500, 2000]))
    assert list(out) == [4990, 5501, 7002]


def test_unity_time_ignores_frames_that_read_the_clock_late(synthetic, monkeypatch):
    original = Recording.table
    offset_ns = 123_456_789_000
    n = 60
    unity_s = 10 + np.arange(n) / 60
    mono = np.rint(unity_s * 1e9).astype(np.int64) + offset_ns
    mono[[0, 7, 30]] += [1_350_000, 4_000_000, 700_000]

    def table(self, label):
        if label != "unity_frame":
            return original(self, label)
        return {"capture_timestamp_ns": mono, "unity_realtime_s": unity_s}

    monkeypatch.setattr(Recording, "table", table)
    rec = Recording(synthetic)
    t = np.rint(unity_s * 1e9).astype(np.int64)
    np.testing.assert_allclose(rec.to_monotonic("UNITY_REALTIME", t), t + offset_ns, atol=1)
    np.testing.assert_allclose(rec.from_monotonic("UNITY_REALTIME", t + offset_ns), t, atol=1)
