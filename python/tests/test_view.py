"""What the viewer sends, read back from the .rrd file it saves."""

import numpy as np
import pytest
from synthetic_gaze import projecting_head, record_link

from ml2rec import Recording, events
from ml2rec.cli import main
from ml2rec.gaze import camera_in_world, gaze_in_video, gaze_in_world
from ml2rec.sync import column_valid

rr = pytest.importorskip("rerun")
try:
    from rerun.chunk import RrdReader
except ImportError:
    from rerun.experimental import RrdReader

from ml2rec import view as view_module  # noqa: E402

GYROSCOPE = "imu_left_gyroscope"


@pytest.fixture
def rec(synthetic):
    return Recording(synthetic)


def logged(path):
    """Entity -> component -> values in time order; `t` holds the times of the component with the
    most, and `static` what was logged without a time."""
    RrdReader(path).store()  # needs the end of the file
    found = {}
    for chunk in RrdReader(path).stream():
        batch = chunk.to_record_batch()
        entity = found.setdefault(chunk.entity_path, {})
        if "t_ns" not in batch.schema.names:
            entity.setdefault("static", {}).update(batch.to_pydict())
            continue
        # As Python's timedelta the times would lose their nanoseconds.
        t = batch.column("t_ns").cast("int64").to_numpy()
        for key in batch.schema.names:
            if key not in ("t_ns", "rerun.controls.RowId"):
                entity.setdefault(key, []).extend(
                    zip(t, batch.column(key).to_pylist(), strict=True)
                )
    out = {}
    for path_, entity in found.items():
        out[path_] = {"static": entity.pop("static", {})}
        for key, rows in entity.items():
            rows.sort(key=lambda row: row[0])
            out[path_][key] = [value for _, value in rows]
            if len(rows) > len(out[path_].get("t", [])):
                out[path_]["t"] = np.array([time for time, _ in rows], np.int64)
    return out


@pytest.fixture
def show(rec, tmp_path):
    def show(**options):
        path = tmp_path / "out.rrd"
        view_module.view(rec, save=path, **options)
        return logged(path)

    return show


def scalars(entity):
    return np.array([np.nan if v is None else v for row in entity["Scalars:scalars"] for v in row])


def test_gaze_plots_have_their_own_times_and_gaps(rec, show):
    g = rec.table("eye_gaze")
    g["gaze_valid"][7] = False
    g["left/pupil_valid"][9] = False
    # Pupil sizes are older than the gaze; one that was read twice is older than the one before.
    g["left/pupil_timestamp_ns"] = g["tracker_timestamp_ns"] - 83_000_000
    g["left/pupil_timestamp_ns"][30] -= 20_000_000
    out = show()
    combined = out["/plots/confidence/combined"]
    np.testing.assert_array_equal(combined["t"], rec.times_ns("eye_gaze"))
    expected = np.where(g["gaze_valid"], g["gaze_confidence"], np.nan)
    np.testing.assert_array_equal(scalars(combined), expected)
    pupil = out["/plots/pupil_diameter/left"]
    order = np.argsort(g["left/pupil_timestamp_ns"], kind="stable")
    np.testing.assert_array_equal(pupil["t"], g["left/pupil_timestamp_ns"][order])
    expected = np.where(g["left/pupil_valid"], g["left/pupil_diameter"], np.nan)[order]
    np.testing.assert_array_equal(scalars(pupil), expected)
    assert np.isnan(expected).sum() == 1 and list(order[28:31]) == [28, 30, 29]
    assert set(out) >= {f"/plots/{p}/{s}" for p in ("openness",) for s in ("left", "right")}


def test_a_per_eye_sample_without_a_time_is_left_out(rec, show):
    g = rec.table("eye_gaze")
    g["right/geometric_timestamp_ns"][[0, 12]] = [0, -5]
    g["right/geometric_valid"][[0, 12]] = False
    t = show()["/plots/openness/right"]["t"]
    assert len(t) == len(g["right/geometric_timestamp_ns"]) - 2 and t.min() > 0


def test_the_imu_is_plotted_by_sample(rec, show, monkeypatch):
    monkeypatch.setattr(view_module, "TABLE_PART_RECORDS", 7)
    out = show()
    s = rec.samples(GYROSCOPE)
    plot = out[f"/plots/gyroscope/{GYROSCOPE}"]
    np.testing.assert_array_equal(plot["t"], s["capture_timestamp_ns"])
    np.testing.assert_array_equal(
        np.array(plot["Scalars:scalars"]), s["angular_velocity_rad_per_s"]
    )
    assert plot["static"]["SeriesLines:names"][0] == [f"{GYROSCOPE} {a}" for a in "xyz"]
    assert len(out["/plots/accelerometer/imu_right_accelerometer"]["t"]) > 3000


def test_frame_times_and_the_device(rec, show):
    d = rec.table("device_status")
    d["thermal_status"][0] = -1  # not known
    out = show()
    u = rec.table("unity_frame")
    app = out["/plots/frame_time_ms/app"]
    np.testing.assert_array_equal(app["t"], u["capture_timestamp_ns"])
    np.testing.assert_allclose(scalars(app), u["delta_time_s"] * 1e3)
    video = out["/plots/frame_time_ms/rgb_cv"]
    t = rec.times_ns("rgb_cv")
    np.testing.assert_array_equal(video["t"], t[1:])
    np.testing.assert_allclose(scalars(video), np.diff(t) * 1e-6)
    assert scalars(out["/plots/device/battery_percent"]) == [90]
    assert np.isnan(scalars(out["/plots/device/thermal_status"])).all()


def test_the_head_and_its_path(rec, show):
    h = rec.table("head_pose")
    h["xr_location_flags"][50:60] = 0
    out = show()
    head = out["/world/head"]
    tracked = column_valid(rec, "head_pose", "T_world_head_qxyzw")
    np.testing.assert_array_equal(head["t"], rec.times_ns("head_pose"))
    q = np.array([row[0] for row in head["Transform3D:quaternion"]])
    np.testing.assert_allclose(q[tracked], h["T_world_head_qxyzw"][tracked], atol=1e-7)
    assert not q[~tracked].any()  # Rerun hides an entity whose quaternion is zero
    position = np.array([row[0] for row in head["Transform3D:translation"]])
    np.testing.assert_allclose(position[tracked], h["T_world_head_txyz_m"][tracked], atol=1e-6)
    strips = out["/world/head_path"]["static"]["LineStrips3D:strips"][0]
    assert [len(s) for s in strips] == [50, len(tracked) - 60]
    np.testing.assert_allclose(strips[1][0], h["T_world_head_txyz_m"][60], atol=1e-6)


def test_the_gaze_rays(rec, show):
    rec.table("eye_gaze")["gaze_valid"][11] = False
    out = show()
    rays = gaze_in_world(rec)
    arrows = out["/world/gaze"]
    np.testing.assert_array_equal(arrows["t"], rays.t_ns)
    assert [len(row) for row in arrows["Arrows3D:vectors"]] == list(rays.valid.astype(int))
    assert not rays.valid[11]
    vectors = np.array([row[0] for row in arrows["Arrows3D:vectors"] if row])
    np.testing.assert_allclose(vectors, rays.direction[rays.valid], atol=1e-6)
    origins = np.array([row[0] for row in arrows["Arrows3D:origins"] if row])
    np.testing.assert_allclose(origins, rays.origin_m[rays.valid], atol=1e-6)


def test_the_rendered_views(rec, show):
    r = rec.table("rendered_pose")
    r["in_world"][3] = False
    out = show()
    right = out["/world/rendered_pose/right"]
    q = np.array([row[0] for row in right["Transform3D:quaternion"]])
    shown = np.asarray(r["in_world"], bool)
    np.testing.assert_allclose(q[shown], r["T_world_rightview_qxyzw"][shown], atol=1e-7)
    assert not q[~shown].any()


@pytest.mark.parametrize("label", ["rgb_cv", "rgb_mr"])
def test_the_video_is_sent_as_recorded(rec, show, label):
    out = show()
    video = rec.video(label)
    sent = out[f"/mlworld/{label}/video"]
    np.testing.assert_array_equal(sent["t"], video.timestamps_ns)
    assert [bytes(s[0]) for s in sent["VideoStream:sample"]] == [
        video.packet(i) for i in range(len(video))
    ]
    keys = [k[0] for k in sent["VideoStream:is_keyframe"]]
    assert keys == list(video.table["image_key_frame_index"] == 0)
    assert sent["static"]["VideoStream:codec"] == [[rr.VideoCodec.H265.value]]


def test_without_the_link_the_camera_is_in_mlworld_and_the_reason_is_said(rec, show, capsys):
    v = rec.table("rgb_cv")
    v["pose_valid"][:] = True
    v["pose_valid"][5] = False
    out = show()
    camera = out["/mlworld/rgb_cv"]
    q = np.array([row[0] for row in camera["Transform3D:quaternion"]])
    np.testing.assert_allclose(q[6:], v["T_mlworld_camera_qxyzw"][6:])
    assert not q[5].any()
    assert "/world/rgb_cv" not in out and "/mlworld/rgb_cv/gaze" not in out
    said = capsys.readouterr().err
    assert said.count("rgb_cv: the gaze in it and its camera in world are not shown") == 1
    assert "rgb_cv has no T_world_head" in said


def test_with_the_link_the_camera_and_the_gaze_point_are_shown(rec, show, capsys):
    record_link(rec, *projecting_head(rec))
    v = rec.table("rgb_cv")
    v["focal_length_px"][40:] += 10  # the intrinsics change once
    v["T_mlworld_head_qxyzw"][20] = 0  # a frame without a gaze point
    out = show()
    assert "rgb_cv:" not in capsys.readouterr().err
    camera = out["/world/rgb_cv"]
    expected = camera_in_world(rec, "rgb_cv")
    known = np.isfinite(expected.qxyzw).all(axis=1)
    q = np.array([row[0] for row in camera["Transform3D:quaternion"]])
    np.testing.assert_allclose(q[known], expected.qxyzw[known], atol=1e-6)
    p = np.array([row[0] for row in camera["Transform3D:translation"]])
    np.testing.assert_allclose(p[known], expected.txyz_m[known], atol=1e-6)
    assert not q[~known].any() and not known[20]
    # Rerun's pinhole matrices are column-major.
    matrices = [np.reshape(m[0], (3, 3)).T for m in camera["Pinhole:image_from_camera"]]
    np.testing.assert_allclose(matrices[0], [[500, 0, 321.5], [0, 510, 238.5], [0, 0, 1]])
    np.testing.assert_allclose(matrices[1], [[510, 0, 321.5], [0, 520, 238.5], [0, 0, 1]])
    assert camera["Pinhole:resolution"] == [[[640, 480]]] * 2
    assert camera["static"]["Pinhole:camera_xyz"] == [
        [rr.ViewCoordinates.RUB.as_arrow_array()[0].as_py()]
    ]
    points = gaze_in_video(rec, "rgb_cv")
    gaze = out["/world/rgb_cv/gaze"]
    ok = np.isfinite(points.pixel).all(axis=1)
    assert ok.sum() > 80 and not ok[20]
    assert [len(row) for row in gaze["Points2D:positions"]] == list(ok.astype(int))
    shown = np.array([row[0] for row in gaze["Points2D:positions"] if row])
    np.testing.assert_allclose(shown, points.pixel[ok] + 0.5, atol=1e-4)
    green = (60 << 24) | (220 << 16) | (60 << 8) | 255
    assert {row[0] for row in gaze["Points2D:colors"] if row} == {green}
    assert "/world/rgb_mr" not in out and "/mlworld/rgb_mr" in out


def test_frames_without_an_mltime_are_counted_once(rec, show, capsys):
    record_link(rec, *projecting_head(rec))
    v = rec.table("rgb_cv")
    v["capture_time_source"][[3, 4, 50]] = 2
    v["T_world_head_qxyzw"][[3, 4, 50]] = np.nan
    show()
    said = capsys.readouterr().err
    assert said.count("rgb_cv: 3 of 90 frames have no MLTime") == 1
    assert "the gaze in them and their camera are not shown" in said


def test_calibration_and_events(rec, show):
    out = show()
    c = rec.table("calibration")
    fit = out["/states/headset_fit"]
    np.testing.assert_array_equal(fit["t"], c["capture_timestamp_ns"])
    assert fit["StateChange:state"][-1] == ["good"]
    assert out["/states/eye_calibration"]["StateChange:state"][-1] == ["fine"]
    trial = out["/states/span/trial"]
    assert trial["StateChange:state"] == [["trial"], [""]]
    assert np.diff(trial["t"]) == [10**9]
    assert out["/states/span/open"]["StateChange:state"] == [["open"]]
    states = [["focus_lost"], ["focus_gained"], ["pause"], ["resume"]]
    assert out["/states/app"]["StateChange:state"] == states
    text = [row[0] for row in out["/events"]["TextLog:text"]]
    assert text == [
        'mark second {"n": 1}',
        'begin trial {"side": "left"}',
        'mark second {"n": 1}',
        "end trial",
        "begin open",
        "app focus_lost",
        'mark second {"n": 1}',
        "app focus_gained",
        "app pause",
        "app resume",
    ]


def test_a_state_with_no_name_is_shown_as_its_number(rec, show):
    rec.table("calibration")["headset_fit"][-1] = 9
    assert show()["/states/headset_fit"]["StateChange:state"][-1] == ["9"]


def test_spans_of_one_name_may_overlap(rec, show, monkeypatch):
    two = [events.Span(10**12, 5 * 10**12, "trial", None, None)]
    two.append(events.Span(3 * 10**12, 8 * 10**12, "trial", None, None))
    monkeypatch.setattr(events, "spans", lambda rec: two)
    trial = show()["/states/span/trial"]
    assert list(trial["t"]) == [k * 10**12 for k in (1, 3, 5, 8)]
    assert trial["StateChange:state"] == [["trial"]] * 3 + [[""]]


def test_streams_without_samples_are_left_out(rec, show, monkeypatch):
    empty = ("rendered_pose", "device_status", "rgb_mr", "imu_right_gyroscope")
    original = Recording.count
    monkeypatch.setattr(Recording, "count", lambda s, x: 0 if x in empty else original(s, x))
    for label in empty:
        rec._tables[label] = {"record_timestamp_s": np.zeros(0)}
    out = show()
    assert not [e for e in out if any(label in e for label in empty)]
    assert "/plots/device" not in out and "/world/rgb_cv" not in out


def test_some_streams(rec, show):
    out = show(streams=["eye_gaze", "calibration"])
    assert "/world/gaze" in out and "/states/headset_fit" in out
    left_out = ("rgb", "world/head", "imu", "events", "frame_time", "span", "device")
    assert not [e for e in out if any(word in e for word in left_out)]


def test_subsampling_thins_the_sampled_streams_only(rec, show, monkeypatch):
    monkeypatch.setattr(view_module, "TABLE_PART_RECORDS", 7)
    out = show(subsample=3)
    t = rec.times_ns("eye_gaze")
    np.testing.assert_array_equal(out["/plots/confidence/combined"]["t"], t[::3])
    imu = rec.samples(GYROSCOPE)["capture_timestamp_ns"]
    np.testing.assert_array_equal(out[f"/plots/gyroscope/{GYROSCOPE}"]["t"], imu[::3])
    assert len(out["/mlworld/rgb_cv/video"]["t"]) == 90
    assert len(out["/states/headset_fit"]["t"]) == len(rec.times_ns("calibration"))


def test_skipping_cuts_the_recording(rec, show):
    begin, end = rec.span_ns
    out = show(skip_begin_s=1.1, skip_end_s=0.5)
    first, last = begin + 1_100_000_000, end - 500_000_000
    t = rec.times_ns("eye_gaze")
    np.testing.assert_array_equal(
        out["/plots/confidence/combined"]["t"], t[(t >= first) & (t <= last)]
    )
    video = rec.times_ns("rgb_cv")
    sent = out["/mlworld/rgb_cv/video"]["t"]
    # The video starts at the keyframe before the cut, frame 30 of a group of 30.
    assert sent[0] == video[30] < first <= video[33]
    assert sent[-1] == video[video <= last][-1]
    fit = out["/states/headset_fit"]
    assert fit["t"][0] == first and fit["StateChange:state"] == [["good"]]
    assert out["/states/span/trial"]["t"][0] == first


def test_the_command(synthetic, tmp_path):
    path = tmp_path / "view.rrd"
    args = ["view", str(synthetic), "--save", str(path), "--streams", "head_pose"]
    assert main([*args, "--subsample", "2", "--skip-begin", "1", "--skip-end", "1"]) == 0
    head = logged(path)["/world/head"]["t"]
    t = Recording(synthetic).times_ns("head_pose")
    assert 25 <= len(head) <= 31 and (np.diff(np.searchsorted(t, head)) == 2).all()
    with pytest.raises(SystemExit, match="no stream rgb_front"):
        main(["view", str(synthetic), "--save", str(path), "--streams", "rgb_front"])
