import numpy as np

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
