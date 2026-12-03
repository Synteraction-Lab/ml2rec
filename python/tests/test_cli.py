import csv
import json
import shutil

import pytest

from ml2rec.cli import main
from ml2rec.reader import Recording


def test_check_passes_a_good_recording(synthetic):
    assert main(["check", str(synthetic)]) == 0


@pytest.mark.parametrize("content", [b"not a recording", None])
def test_check_fails_a_file_it_cannot_read(tmp_path, content):
    path = tmp_path / "x.vrs"
    if content is not None:
        path.write_bytes(content)
    assert main(["check", str(path)]) == 2


@pytest.fixture
def copy(synthetic, tmp_path):
    folder = tmp_path / "session"
    folder.mkdir()
    return shutil.copy(synthetic, folder / "recording.vrs")


def test_check_writes_nothing_for_a_file_on_its_own(copy):
    assert main(["check", str(copy)]) == 0
    assert [p.name for p in copy.parent.iterdir()] == ["recording.vrs"]


def test_check_writes_next_to_a_recording_in_a_session_folder(copy, monkeypatch):
    (copy.parent / "session.json").write_text("{}")
    monkeypatch.chdir(copy.parent)
    assert main(["check", "recording.vrs"]) == 0
    out = copy.parent / "derived" / "check"
    summary = json.loads((out / "summary.json").read_text())
    assert (summary["status"], summary["thresholds_version"]) == ("PASS", 2)
    assert {s["label"] for s in summary["streams"]} >= {"eye_gaze", "rgb_cv"}
    assert (out / "drops.csv").read_text().split() == [
        "stream,last_sample_ns,next_sample_ns,missing_samples"
    ]


def test_check_writes_where_it_is_told(copy, tmp_path):
    (copy.parent / "session.json").write_text("{}")
    assert main(["check", str(copy), "--out", str(tmp_path / "a" / "b")]) == 0
    assert (tmp_path / "a" / "b" / "summary.json").exists()
    assert not (copy.parent / "derived").exists()


def test_a_file_that_cannot_be_read_replaces_an_old_result(copy):
    (copy.parent / "session.json").write_text("{}")
    assert main(["check", str(copy)]) == 0
    copy.write_bytes(b"not a recording")
    assert main(["check", str(copy)]) == 2
    summary = json.loads((copy.parent / "derived/check/summary.json").read_text())
    assert summary["status"] == "FAIL"
    assert "cannot be read" in summary["messages"][0]


def test_the_drops_are_listed(copy, tmp_path, monkeypatch):
    original = Recording.table
    t = original(Recording(copy), "eye_gaze")["tracker_timestamp_ns"]

    def table(self, label):
        out = original(self, label)
        if label == "eye_gaze":
            keep = [i for i in range(len(t)) if i not in (50, 51, 90)]
            out = {k: v[keep] for k, v in out.items()}
        return out

    monkeypatch.setattr(Recording, "table", table)
    assert main(["check", str(copy), "--out", str(tmp_path)]) == 2
    with open(tmp_path / "drops.csv") as f:
        rows = list(csv.DictReader(f))
    assert [tuple(r.values()) for r in rows] == [
        ("eye_gaze", str(t[49]), str(t[52]), "2"),
        ("eye_gaze", str(t[89]), str(t[91]), "1"),
    ]
    summary = json.loads((tmp_path / "summary.json").read_text())
    assert all("gaps" not in s for s in summary["streams"])


def test_resolve_says_what_a_configuration_records(tmp_path, capsys):
    path = tmp_path / "config.json"
    path.write_text('{"version": 1, "preset": "cv_mr", "streams": {"rgb_mr": {"enabled": false}}}')
    assert main(["resolve", str(path)]) == 0
    out = capsys.readouterr().out
    assert "preset=cv_mr" in out and "resume_after_sleep=false" in out
    assert "  rgb_cv: " in out and "  rgb_mr" not in out
    assert "  calibration  (added: streams.eye_gaze)" in out
    assert "outputs unsupported: gaze_point_in_rgb_mr needs rgb_mr" in out


def test_resolve_prints_the_whole_configuration_as_json(tmp_path, capsys):
    path = tmp_path / "config.json"
    path.write_text('{"version": 1, "streams": {"eye_gaze": {}}}')
    assert main(["resolve", str(path), "--json"]) == 0
    printed = json.loads(capsys.readouterr().out)
    assert "eye_gaze" in printed["streams"] and "added" in printed
    assert "com.magicleap.permission.EYE_TRACKING" in printed["permissions"]
    assert printed["encoder_sessions"] == 0 and printed["bytes_per_second"] > 0


def test_resolve_gives_what_csharp_estimates(tmp_path, capsys):
    """cv_mr, as RecordingConfig's ResolvedConfig has it: two cameras and their encoders."""
    path = tmp_path / "config.json"
    path.write_text('{"version": 1, "preset": "cv_mr"}')
    assert main(["resolve", str(path), "--json"]) == 0
    printed = json.loads(capsys.readouterr().out)
    assert "android.permission.CAMERA" in printed["permissions"]
    assert printed["encoder_sessions"] == 2
    assert main(["resolve", str(path)]) == 0
    out = capsys.readouterr().out
    assert "permissions: " in out and "2 encoder sessions" in out


def test_resolve_lists_every_mistake_and_fails(tmp_path, capsys):
    path = tmp_path / "config.json"
    path.write_text('{"version": 2, "streams": {"lidar": {}}}')
    assert main(["resolve", str(path)]) == 2
    err = capsys.readouterr().err.splitlines()
    assert len(err) >= 2 and any("lidar" in line for line in err)
