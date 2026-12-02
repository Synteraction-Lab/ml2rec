"""Times over a whole recording: the app's gaps, the headset off the head."""

import numpy as np
from test_check import keep, keep_rows, with_table

from ml2rec.lifecycle import Interval, app_gaps, covered_ns, inside, merged, not_worn
from ml2rec.reader import Recording


def test_merges_intervals_that_overlap():
    cover = merged([Interval(5, 9, "a"), Interval(0, 2, "b"), Interval(1, 3, "c")])
    assert cover.tolist() == [[0, 3], [5, 9]]
    assert merged([]).shape == (0, 2)


def test_tells_how_much_of_each_span_is_covered():
    cover = merged([Interval(10, 20, "a"), Interval(30, 40, "b")])
    covered = covered_ns(np.array([0, 15, 0, 41]), np.array([10, 35, 100, 50]), cover)
    assert covered.tolist() == [0, 10, 20, 0]
    assert inside(np.array([9, 10, 19, 20, 35]), cover).tolist() == [False, True, True, False, True]


def fits(monkeypatch, seconds, values):
    def edit(t):
        t = keep_rows(t, np.zeros(len(values), int))
        t0 = t["capture_timestamp_ns"][0]
        time = t0 + np.rint(np.asarray(seconds) * 1e9).astype(np.int64)
        return {**t, "capture_timestamp_ns": time, "headset_fit": np.asarray(values)}

    with_table(monkeypatch, "calibration", edit)


def test_the_headset_is_off_the_head_from_not_worn_to_the_next_fit(synthetic, monkeypatch):
    fits(monkeypatch, [0, 0.5, 1.0, 1.5, 2.0], [2, 1, 3, 1, 1])
    rec = Recording(synthetic)
    t0 = int(rec.table("calibration")["capture_timestamp_ns"][0])
    off = not_worn(rec)
    assert [(i.begin_ns - t0, i.end_ns - t0) for i in off][0] == (500_000_000, 1_000_000_000)
    assert off[1].begin_ns - t0 == 1_500_000_000
    assert off[1].end_ns == rec.span_ns[1]  # still off when the recording ended
    assert off[0].duration_s == 0.5


def test_a_headset_on_the_head_throughout_is_never_off(synthetic):
    assert not_worn(Recording(synthetic)) == []


def test_lists_the_apps_gaps(synthetic):
    rec = Recording(synthetic)
    t0 = rec.span_ns[0]
    gaps = [
        (g.what, round((g.begin_ns - t0) * 1e-9, 2), round(g.duration_s, 2)) for g in app_gaps(rec)
    ]
    assert gaps == [("focus_lost", 1.83, 0.33), ("pause", 2.33, 0.17)]


def test_a_gap_still_open_lasts_to_the_end(synthetic, monkeypatch):
    with_table(monkeypatch, "events", lambda t: keep(t, np.asarray(t["name"]) != "resume"))
    rec = Recording(synthetic)
    pause = app_gaps(rec)[-1]
    assert (pause.what, pause.end_ns) == ("pause", rec.span_ns[1])
