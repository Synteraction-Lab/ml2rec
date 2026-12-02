"""An MP4 has the recorded pictures, and its frame table has the file's times."""

import csv
from dataclasses import replace

import av
import numpy as np
import pytest
from synthetic_clips import read_code, write_packets
from synthetic_gaze import expected_pixel, projecting_head, record_link
from test_video import read_packets

from ml2rec import Recording, TimeDomain
from ml2rec.cli import main
from ml2rec.gaze import UnsupportedError
from ml2rec.mp4 import GAZE_COLOURS, draw_gaze, export_mp4
from ml2rec.reader import VideoStream


@pytest.fixture
def rec(synthetic):
    return Recording(synthetic)


def read_mp4(path):
    """The file's times in ns, its pictures, and its codec tag, size and duration."""
    with av.open(str(path)) as f:
        stream = f.streams.video[0]
        frames = list(f.decode(stream))
        times = [int(frame.pts * stream.time_base * 10**9) for frame in frames]
        pictures = [frame.to_ndarray(format="rgb24") for frame in frames]
        size = stream.width, stream.height
        return times, pictures, (stream.codec_context.codec_tag, size, stream.duration)


def read_table(path):
    with open(path) as f:
        rows = list(csv.DictReader(f))
    return {key: [int(row[key]) for row in rows] for key in rows[0]}


def irregular(rec, label):
    """Gives a video times with jitter, a gap and a rest below a microsecond."""
    v = dict(rec.table(label))
    n = len(v["capture_timestamp_ns"])
    step = np.random.default_rng(1).integers(20_000_000, 40_000_000, n)
    step[40] = 7_000_000_123
    v["capture_timestamp_ns"] = 10**12 + np.cumsum(step)
    v["frame_number"] = v["frame_number"] * 2 + 5
    rec._tables[label] = v


@pytest.mark.parametrize("label", ["rgb_cv", "rgb_mr"])
def test_the_pictures_and_times_are_the_recorded_ones(rec, tmp_path, label):
    irregular(rec, label)
    mp4, table = export_mp4(rec, tmp_path / "new", [label])
    assert (mp4.name, table.name) == (f"{label}.mp4", f"{label}_frames.csv")
    times, pictures, (tag, _, duration) = read_mp4(mp4)
    video, rows = rec.video(label), read_table(table)
    assert len(pictures) == len(video) == 90
    for i, picture in enumerate(pictures):
        np.testing.assert_array_equal(picture, video.frame(i))
        assert read_code(picture) == i
    t = rec.times_ns(label)
    assert rows["frame"] == list(range(90))
    assert rows["capture_timestamp_ns"] == list(t)
    assert rows["frame_number"] == list(range(5, 185, 2))
    assert [1000 * p for p in rows["pts_us"]] == times
    assert np.abs(np.array(times) - (t - t[0])).max() <= 500
    assert rows["utc_timestamp_ns"] == list(rec.from_monotonic(TimeDomain.UTC, t))
    assert tag == "hvc1"
    # The last frame is shown as long as the one before it.
    assert duration == rows["pts_us"][-1] * 2 - rows["pts_us"][-2]


def test_every_keyframe_can_be_sought(rec, tmp_path):
    mp4, _ = export_mp4(rec, tmp_path, ["rgb_mr"])
    with av.open(str(mp4)) as f:
        keys = [i for i, p in enumerate(f.demux(video=0)) if p.size and p.is_keyframe]
    assert keys == list(range(0, 90, 15))


def test_all_videos_are_written(rec, tmp_path):
    names = {p.name for p in export_mp4(rec, tmp_path)}
    assert names == {f"rgb_{k}{end}" for k in ("cv", "mr") for end in (".mp4", "_frames.csv")}
    assert names == {p.name for p in tmp_path.iterdir()}


def test_a_video_without_frames_is_left_out(rec, tmp_path, monkeypatch):
    original = Recording.count
    monkeypatch.setattr(
        Recording, "count", lambda s, label: 0 if label == "rgb_cv" else original(s, label)
    )
    rec._tables["rgb_cv"] = {"record_timestamp_s": np.zeros(0)}
    assert {p.stem for p in export_mp4(rec, tmp_path)} == {"rgb_mr", "rgb_mr_frames"}


def test_only_videos_are_written(rec, tmp_path):
    with pytest.raises(UnsupportedError, match="eye_gaze is not a video"):
        export_mp4(rec, tmp_path, ["rgb_cv", "eye_gaze"])


def test_a_video_of_one_frame(rec, tmp_path, monkeypatch):
    rec._tables["rgb_cv"] = {k: v[:1] for k, v in rec.table("rgb_cv").items()}
    monkeypatch.setattr(VideoStream, "__len__", lambda v: 1)
    mp4, table = export_mp4(rec, tmp_path, ["rgb_cv"])
    times, pictures, (_, _, duration) = read_mp4(mp4)
    assert times == [0] and read_code(pictures[0]) == 0
    assert duration == 33333
    assert read_table(table)["pts_us"] == [0]


@pytest.mark.parametrize("recorded", [True, False])
def test_without_time_pairs_the_table_has_no_utc(rec, tmp_path, monkeypatch, recorded):
    if recorded:
        original = Recording.count
        monkeypatch.setattr(
            Recording, "count", lambda s, label: label[:4] != "time" and original(s, label)
        )
    else:
        rec.streams = [s for s in rec.streams if s.label != "time_REALTIME"]
    _, table = export_mp4(rec, tmp_path, ["rgb_cv"])
    assert "utc_timestamp_ns" not in read_table(table)


def test_frames_out_of_order_are_an_error(rec, tmp_path):
    v = dict(rec.table("rgb_cv"))
    v["capture_timestamp_ns"] = v["capture_timestamp_ns"].copy()
    v["capture_timestamp_ns"][33] = v["capture_timestamp_ns"][32] + 400
    rec._tables["rgb_cv"] = v
    with pytest.raises(ValueError, match="rgb_cv: frame 33 is not later"):
        export_mp4(rec, tmp_path, ["rgb_cv"])


def use_clip(monkeypatch, rec, path, size, encoded):
    """Puts another clip in the place of rgb_cv, with a picture size of its own."""
    write_packets(path, 90, *encoded)
    packets = read_packets(path)
    monkeypatch.setattr(VideoStream, "packet", lambda s, i: packets[i])
    original = Recording.configuration
    size = {"image_width": size[0], "image_height": size[1]}
    monkeypatch.setattr(Recording, "configuration", lambda s, label: {**original(s, label), **size})
    return packets


# The encoder pads both to 672x480. The second clip crops that already, but not enough.
@pytest.mark.parametrize(
    ("size", "encoded"), [((640, 480), (672, 480)), ((636, 476), (668, 478)), ((668, 478),) * 2]
)
def test_padding_is_cropped(rec, tmp_path, monkeypatch, size, encoded):
    use_clip(monkeypatch, rec, tmp_path / "p.bin", size, encoded)
    _, pictures, (_, written_size, _) = read_mp4(export_mp4(rec, tmp_path, ["rgb_cv"])[0])
    assert written_size == size
    assert len(pictures) == 90
    for i in range(0, 90, 7):
        assert pictures[i].shape == (*size[::-1], 3)
        np.testing.assert_array_equal(pictures[i], rec.video("rgb_cv").frame(i))


def test_an_encoder_set_up_anew_is_an_error(rec, tmp_path, monkeypatch):
    other = use_clip(monkeypatch, rec, tmp_path / "q.bin", (640, 480), (672, 480))
    packets = use_clip(monkeypatch, rec, tmp_path / "p.bin", (640, 480), (640, 480))
    packets[30] = other[30]
    with pytest.raises(ValueError, match="rgb_cv: the encoder's settings change"):
        export_mp4(rec, tmp_path, ["rgb_cv"])


def test_gaze_that_cannot_be_drawn_is_refused_with_the_reason(rec, tmp_path):
    record_link(rec, *projecting_head(rec))  # for rgb_cv only
    with pytest.raises(UnsupportedError, match="gaze in rgb_mr needs"):
        export_mp4(rec, tmp_path / "new", gaze=True)
    assert not (tmp_path / "new").exists()


@pytest.mark.parametrize("reliable", [True, False])
def test_the_gaze_point_is_drawn(rec, tmp_path, reliable):
    link = projecting_head(rec)
    record_link(rec, *link)
    rec.table("rgb_cv")["T_mlworld_head_qxyzw"][20] = 0  # a frame without a gaze point
    if not reliable:
        g = rec.table("eye_gaze")
        g["fixation_point_in_head_m"] = np.tile([0.0, 0, -1.2], (len(g["gaze_valid"]), 1))
    mp4, table = export_mp4(rec, tmp_path, ["rgb_cv"], gaze=True)
    assert (mp4.name, table.name) == ("rgb_cv_gaze.mp4", "rgb_cv_gaze_frames.csv")
    times, pictures, (tag, _, _) = read_mp4(mp4)
    assert len(pictures) == 90
    assert [1000 * p for p in read_table(table)["pts_us"]] == times
    assert tag == "avc1"
    x, y = np.rint(expected_pixel(0.8 if reliable else 1.1)).astype(int)
    for i in (10, 20, 45, 80):
        clean = rec.video("rgb_cv").frame(i).astype(int)
        difference = np.abs(pictures[i].astype(int) - clean)
        assert read_code(pictures[i]) == i
        drawn = difference.max(axis=2) > 40
        if i == 20:
            assert not drawn.any()
            continue
        rows, columns = np.nonzero(drawn)
        assert abs(columns.mean() - x) < 1 and abs(rows.mean() - y) < 1
        assert len(rows) > 100 and np.ptp(columns) < 40 and np.ptp(rows) < 40
        np.testing.assert_allclose(pictures[i][y, x], GAZE_COLOURS[reliable], atol=25)
        assert difference[~drawn].mean() < 3  # the colours are kept


def test_frames_without_an_mltime_are_counted(rec, tmp_path, capsys):
    record_link(rec, *projecting_head(rec))
    v = rec.table("rgb_cv")
    v["capture_time_source"][[3, 4]] = 2
    v["T_world_head_qxyzw"][[3, 4]] = np.nan
    export_mp4(rec, tmp_path, ["rgb_cv"], gaze=True)
    said = capsys.readouterr().err
    assert said.count("rgb_cv: 2 of 90 frames have no MLTime, so no gaze is drawn in them") == 1
    export_mp4(rec, tmp_path, ["rgb_cv"])
    assert "MLTime" not in capsys.readouterr().err


def test_a_label_cannot_name_a_path(rec, tmp_path):
    rec.__dict__["streams"] = [
        replace(s, label="../rgb_cv") if s.label == "rgb_cv" else s for s in rec.streams
    ]
    mp4, table = export_mp4(rec, tmp_path / "out", ["../rgb_cv"])
    assert (mp4, table) == (tmp_path / "out/___rgb_cv.mp4", tmp_path / "out/___rgb_cv_frames.csv")
    assert sorted(p.name for p in tmp_path.iterdir()) == ["out"]


def test_the_command(synthetic, tmp_path, capsys):
    args = ["export-mp4", str(synthetic), str(tmp_path), "--streams", "rgb_cv"]
    assert main(args) == 0
    assert capsys.readouterr().out.split() == [
        str(tmp_path / "rgb_cv.mp4"),
        str(tmp_path / "rgb_cv_frames.csv"),
    ]
    with pytest.raises(SystemExit, match="gaze in rgb_cv needs .* rgb_cv has no T_world_head"):
        main([*args, "--gaze"])
    with pytest.raises(SystemExit, match="no stream rgb_front; have .*rgb_cv"):
        main(["export-mp4", str(synthetic), str(tmp_path), "--streams", "rgb_front"])


@pytest.mark.parametrize("pixel", [(2.0, 3.0), (639.4, 479.4), (320.0, 240.0), (np.nan, np.nan)])
def test_a_ring_is_drawn_up_to_the_edges(pixel):
    image = np.zeros((480, 640, 3), np.uint8)
    draw_gaze(image, np.array(pixel), True)
    if np.isnan(pixel[0]):
        assert not image.any()
        return
    x, y = np.rint(pixel).astype(int)
    assert tuple(image[y, x]) == GAZE_COLOURS[True]
    rows, columns = np.nonzero(image.any(axis=2))
    radius = 640 / 60
    assert columns.min() >= x - radius - 3 and columns.max() <= x + radius + 3
    assert rows.min() >= y - radius - 3 and rows.max() <= y + radius + 3
    assert image[max(0, y - 11) : y + 12, max(0, x - 11) : x + 12].any(axis=2).sum() > 60
