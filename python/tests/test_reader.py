"""Samples by time, and all streams in time order."""

import numpy as np
import pytest
from synthetic_clips import read_code

from ml2rec import Recording, TimeDomain, TimeQuery
from ml2rec.reader import VideoStream

GYROSCOPE = "imu_left_gyroscope"


@pytest.fixture
def rec(synthetic):
    return Recording(synthetic)


@pytest.mark.parametrize("label", ["eye_gaze", "head_pose", "rgb_cv", GYROSCOPE, "time_XR_TIME"])
def test_get_at_and_between_samples(rec, label):
    t = rec.times_ns(label)
    for query in TimeQuery:
        assert rec.get(label, t[1], query=query).index == 1
    assert rec.get(label, t[1] + 1, query=TimeQuery.BEFORE).index == 1
    assert rec.get(label, t[1] + 1, query=TimeQuery.AFTER).index == 2
    assert rec.get(label, t[1] + 1).index == 1
    assert rec.get(label, t[2] - 1).index == 2


@pytest.mark.parametrize("label", ["eye_gaze", "rgb_cv", GYROSCOPE])
def test_get_before_the_first_and_after_the_last(rec, label):
    t = rec.times_ns(label)
    before, after = t[0] - 1, t[-1] + 1
    assert rec.get(label, before, query=TimeQuery.BEFORE) is None
    assert rec.get(label, before, query=TimeQuery.AFTER).index == 0
    assert rec.get(label, before, query=TimeQuery.CLOSEST).index == 0
    assert rec.get(label, after, query=TimeQuery.BEFORE).index == len(t) - 1
    assert rec.get(label, after, query=TimeQuery.AFTER) is None
    assert rec.get(label, after, query=TimeQuery.CLOSEST).index == len(t) - 1


def test_a_sample_has_its_columns_and_times(rec):
    s = rec.get("eye_gaze", rec.times_ns("eye_gaze")[7])
    g = rec.table("eye_gaze")
    assert s["gaze_confidence"] == g["gaze_confidence"][7]
    np.testing.assert_array_equal(s["gaze_direction_in_head"], g["gaze_direction_in_head"][7])
    assert s.keys() == list(g)
    assert s.t_ns == s.t(TimeDomain.MONOTONIC) == g["tracker_timestamp_ns"][7]
    assert abs(s.t(TimeDomain.XR) - g["tracker_xr_time_ns"][7]) < 2000


@pytest.mark.parametrize("domain", list(TimeDomain))
def test_get_in_another_clock(rec, domain):
    t = int(rec.times_ns("eye_gaze")[20])
    at = int(rec.from_monotonic(domain, t)[0])
    s = rec.get("eye_gaze", at, domain)
    assert s.index == 20
    assert s.t(domain) == pytest.approx(at, abs=1)


def test_the_imu_is_queried_by_sample(rec):
    s = rec.get(GYROSCOPE, rec.samples(GYROSCOPE)["capture_timestamp_ns"][1234])
    assert s["angular_velocity_rad_per_s"][1] == pytest.approx(1234 / 4096)


def test_a_video_sample_decodes_its_frame(rec):
    t = rec.times_ns("rgb_mr")
    assert read_code(rec.get("rgb_mr", t[41]).frame()) == 41


def test_iter_all_has_every_sample_once_in_time_order(rec):
    samples = list(rec.iter_all())
    t = np.array([s.t_ns for s in samples])
    assert np.all(np.diff(t) >= 0)
    for s in rec.streams:
        index = [x.index for x in samples if x.label == s.label]
        assert index == list(range(len(rec.times_ns(s.label)))), s.label
    for s in samples[::97]:
        assert s.t_ns == rec.times_ns(s.label)[s.index]


def test_iter_all_of_some_streams(rec):
    labels = {s.label for s in rec.iter_all(["rgb_cv", "eye_gaze"])}
    assert labels == {"rgb_cv", "eye_gaze"}
    assert list(rec.iter_all([])) == []
    with pytest.raises(KeyError, match="no_such"):
        list(rec.iter_all(["no_such"]))


def test_iter_all_skips_the_begin_and_the_end_of_the_recording(rec):
    begin, end = rec.span_ns[0] - 4 * 10**8, rec.span_ns[1] + 2 * 10**8
    rec.span_ns = begin, end  # as if another stream were longer
    t = [s.t_ns for s in rec.iter_all(["rgb_cv"], skip_begin_s=1, skip_end_s=0.5)]
    every = rec.times_ns("rgb_cv")
    assert t == list(every[(every >= begin + 10**9) & (every <= end - 5 * 10**8)])
    assert 50 < len(t) < 70
    assert list(rec.iter_all(skip_begin_s=2, skip_end_s=2)) == []


def test_time_pairs_and_statistics_do_not_widen_the_span(rec, monkeypatch):
    begin, end = rec.span_ns
    original = Recording.table

    def table(self, label):
        t = original(self, label)
        for key in ("monotonic_timestamp_ns", "capture_timestamp_ns"):
            if (label.startswith("time_") or label == "stats") and key in t:
                t = {**t, key: t[key] + 10**10}
        return t

    monkeypatch.setattr(Recording, "table", table)
    assert Recording(rec.path).span_ns == (begin, end)


def test_iter_all_subsamples(rec):
    n = len(rec.times_ns("eye_gaze"))
    both = ["eye_gaze", "rgb_cv"]
    assert [s.index for s in rec.iter_all(["eye_gaze"], subsample=5)] == list(range(0, n, 5))
    s = list(rec.iter_all(both, subsample={"rgb_cv": 10}))
    assert [x.index for x in s if x.label == "rgb_cv"] == list(range(0, 90, 10))
    assert sum(x.label == "eye_gaze" for x in s) == n


def test_iter_all_decodes_nothing_by_itself_and_each_frame_once(rec, monkeypatch):
    read = []
    original = VideoStream.packet
    monkeypatch.setattr(VideoStream, "packet", lambda s, i: read.append(i) or original(s, i))
    samples = list(rec.iter_all(["rgb_cv"]))
    assert read == []
    for s in samples:
        assert read_code(s.frame()) == s.index
    assert read == list(range(90))
