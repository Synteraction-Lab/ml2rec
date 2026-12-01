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
