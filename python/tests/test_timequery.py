import numpy as np
import pytest

from ml2rec.reader import Recording
from ml2rec.timequery import TimeDomain, TimeQuery, index_at, interpolate_pairs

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


def test_one_pair_is_an_offset():
    assert list(interpolate_pairs([100], [350], [0, 100, 200])) == [250, 350, 450]


def test_utc_converts_to_the_nanosecond():
    utc = 1_760_000_000_123_456_789
    src = np.array([10_000_000_000_001, 11_000_000_000_001])
    for t in (0, 1, 999_999_999, 1_000_000_000):
        assert interpolate_pairs(src, src + utc, src[:1] + t)[0] == src[0] + t + utc
        assert interpolate_pairs(src + utc, src, src[:1] + t + utc)[0] == src[0] + t


def test_a_clock_set_back_converts_only_where_it_is_unambiguous():
    utc = np.array([100, 200, 300, 150, 250, 350])  # set back by 150 after the third pair
    mono = np.array([0, 100, 200, 300, 400, 500])
    out = interpolate_pairs(utc, mono, [50, 120, 320, 400])
    assert list(out) == [-50, 20, 470, 550]
    for t in (150, 180, 300):
        with pytest.raises(ValueError, match="set back"):
            interpolate_pairs(utc, mono, [120, t])


def test_a_clock_set_back_past_its_start():
    utc = np.array([1000, 1100, 0, 100])
    mono = np.array([0, 100, 200, 300])
    assert list(interpolate_pairs(utc, mono, [-10, 50, 1050, 1200])) == [190, 250, 50, 200]
    with pytest.raises(ValueError, match="never"):
        interpolate_pairs(utc, mono, [500])


@pytest.mark.parametrize("domain", list(TimeDomain))
def test_every_clock_converts_there_and_back(synthetic, domain):
    rec = Recording(synthetic)
    t = rec.table("eye_gaze")["tracker_timestamp_ns"]
    other = rec.from_monotonic(domain, t)
    assert other.dtype == np.int64
    np.testing.assert_allclose(rec.to_monotonic(domain, other), t, atol=1)


def test_the_recordings_own_clock_is_not_changed(synthetic):
    rec = Recording(synthetic)
    assert list(rec.to_monotonic(TimeDomain.MONOTONIC, [5, 7])) == [5, 7]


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
    np.testing.assert_allclose(rec.to_monotonic(TimeDomain.UNITY, t), t + offset_ns, atol=1)
    np.testing.assert_allclose(rec.from_monotonic(TimeDomain.UNITY, t + offset_ns), t, atol=1)
