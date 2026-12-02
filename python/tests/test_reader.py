"""Samples by time, and all streams in time order."""

import numpy as np
import pytest
from synthetic_clips import read_code

from ml2rec import Recording, TimeDomain, TimeQuery
from ml2rec.reader import VideoStream, _joined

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


def assert_same(a, b):
    assert list(a) == list(b)
    for key in a:
        assert type(a[key]) is type(b[key]) and len(a[key]) == len(b[key]), key
        for x, y in zip(a[key], b[key], strict=True):
            np.testing.assert_array_equal(x, y)


@pytest.mark.parametrize("records", [1, 7, 4096])
def test_parts_of_a_table_make_the_whole(rec, records):
    for s in rec.streams:
        table, parts = rec.table(s.label), list(rec.table_chunks(s.label, records))
        n = rec.count(s.label)
        sizes = [len(p["record_timestamp_s"]) for p in parts]
        assert sizes == [min(records, n - i) for i in range(0, n, records)], s.label
        assert_same(_joined(parts), table)


def test_an_imu_table_keeps_one_vector_per_record_when_their_lengths_differ():
    part = {"record_timestamp_s": np.zeros(2), "t": np.zeros((2, 3))}
    uneven = {"record_timestamp_s": np.zeros(2), "t": [np.ones(3), np.ones(4)]}
    assert [len(t) for t in _joined([part, uneven])["t"]] == [3, 3, 3, 4]
    assert _joined([part, part])["t"].shape == (4, 3)


@pytest.mark.parametrize("records", [1, 7, 4096])
def test_parts_of_the_samples_make_all_of_them(rec, records):
    for s in rec.streams:
        assert_same(_joined(list(rec.sample_chunks(s.label, records))), rec.samples(s.label))


def test_a_sample_the_imu_repeats_is_there_once(rec, monkeypatch):
    table = rec.table(GYROSCOPE)
    again = {k: list(v) for k, v in table.items()}
    for key in ("capture_timestamp_ns", "capture_mltime_ns", "angular_velocity_rad_per_s"):
        again[key][9] = np.concatenate([again[key][8][-2:], again[key][9]])
        again[key][10] = np.concatenate([again[key][10][:3], again[key][10][1:]])
    parts = [{k: v[i : i + 9] for k, v in again.items()} for i in range(0, rec.count(GYROSCOPE), 9)]
    monkeypatch.setattr(Recording, "table_chunks", lambda *_: iter(parts))
    other = Recording(rec.path)
    assert sum(map(len, other.table(GYROSCOPE)["capture_mltime_ns"])) == 4 + sum(
        map(len, table["capture_mltime_ns"])
    )
    for samples in (other.samples(GYROSCOPE), _joined(list(other.sample_chunks(GYROSCOPE)))):
        for key in ("capture_timestamp_ns", "angular_velocity_rad_per_s"):
            np.testing.assert_array_equal(samples[key], rec.samples(GYROSCOPE)[key])


def test_the_span_is_found_without_reading_the_imu(rec):
    begin, end = rec.span_ns
    assert not any(label.startswith("imu") for label in rec._tables)
    times = [rec.times_ns(s.label) for s in rec.streams if s.in_span]
    assert (begin, end) == (min(t.min() for t in times), max(t.max() for t in times))
    rec.streams = [s for s in rec.streams if s.is_imu]
    del rec.span_ns
    rec._tables.clear()
    t = rec.times_ns(GYROSCOPE)
    rec._tables.clear()
    assert rec.span_ns == (t.min(), t.max())
    assert not rec._tables


def test_tells_that_the_app_stopped_the_recording(synthetic):
    assert Recording(synthetic).end_reason == "stop"


def test_a_recording_cut_off_has_no_end_reason(synthetic, tmp_path):
    cut = tmp_path / "cut.vrs"
    cut.write_bytes(synthetic.read_bytes()[: synthetic.stat().st_size // 2])
    assert Recording(cut).end_reason is None
