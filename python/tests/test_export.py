"""Exported tables hold what the reader gives."""

import csv
import shutil
import sys
from dataclasses import replace

import numpy as np
import pytest

from ml2rec import Recording
from ml2rec.cli import main
from ml2rec.export import export_tables

GYROSCOPE = "imu_left_gyroscope"


@pytest.fixture
def rec(synthetic):
    return Recording(synthetic)


def flat(table, name):
    if name in table:
        return np.asarray(table[name])
    vector, k = name.rsplit("_", 1)
    return table[vector][:, int(k)]


def test_csv_has_every_value(rec, tmp_path):
    paths = export_tables(rec, tmp_path / "new", "csv")
    assert sorted(p.name for p in paths) == sorted(f"{s.label}.csv" for s in rec.streams)
    for path in paths:
        table = rec.samples(path.stem)
        with open(path) as f:
            header, *rows = csv.reader(f)
        assert len(rows) == len(rec.times_ns(path.stem)) > 0
        for name, column in zip(header, zip(*rows, strict=True), strict=True):
            values = flat(table, name)
            if values.dtype.kind == "f":
                np.testing.assert_array_equal(np.array(column, float), values)
            else:
                assert list(column) == [str(v) for v in values], (path.stem, name)
        numbers = sum(np.asarray(v).reshape(len(rows), -1).shape[1] for v in table.values())
        assert len(header) == numbers


def test_npz_keeps_vectors_together(rec, tmp_path):
    (path,) = export_tables(rec, tmp_path, "npz", ["head_pose"])
    with np.load(path, allow_pickle=False) as out:
        assert set(out) == set(rec.table("head_pose"))
        for name, values in rec.table("head_pose").items():
            np.testing.assert_array_equal(out[name], values)
            assert out[name].dtype == values.dtype


def test_parquet(rec, tmp_path):
    pq = pytest.importorskip("pyarrow.parquet")
    for path in export_tables(rec, tmp_path, "parquet", [GYROSCOPE, "rgb_cv"]):
        table, out = rec.samples(path.stem), pq.read_table(path)
        assert out.num_rows == len(rec.times_ns(path.stem))
        for name in out.column_names:
            np.testing.assert_array_equal(out[name].to_numpy(), flat(table, name))


def test_parquet_without_pyarrow_says_what_to_install(rec, tmp_path, monkeypatch):
    monkeypatch.setitem(sys.modules, "pyarrow", None)
    with pytest.raises(ImportError, match=r"ml2rec\[parquet\]"):
        export_tables(rec, tmp_path, "parquet", ["head_pose"])


def test_the_command(synthetic, tmp_path, capsys):
    args = ["export", str(synthetic), str(tmp_path), "--format", "npz", "--streams", GYROSCOPE]
    assert main(args) == 0
    assert capsys.readouterr().out.split() == [str(tmp_path / f"{GYROSCOPE}.npz")]
    assert (tmp_path / f"{GYROSCOPE}.npz").exists()


@pytest.mark.parametrize("session", [True, False])
def test_the_command_writes_next_to_the_recording_by_default(synthetic, tmp_path, session):
    folder = tmp_path / "session"
    folder.mkdir()
    shutil.copy(synthetic, folder / "recording.vrs")
    if session:
        (folder / "session.json").write_text("{}")
    assert main(["export", str(folder / "recording.vrs"), "--streams", "head_pose"]) == 0
    out = folder / "derived" / "tables" if session else folder
    assert (out / "head_pose.csv").exists()


def relabelled(rec, labels):
    """The recording with some streams' labels changed, as a file could have them."""
    rec.__dict__["streams"] = [replace(s, label=labels.get(s.label, s.label)) for s in rec.streams]


def test_a_label_cannot_name_a_path(rec, tmp_path):
    relabelled(rec, {"head_pose": "../up/head_pose", "eye_gaze": "/abs/x"})
    paths = export_tables(rec, tmp_path / "out", "csv", ["../up/head_pose", "/abs/x"])
    assert [p.name for p in paths] == ["___up_head_pose.csv", "_abs_x.csv"]
    assert sorted(tmp_path.rglob("*.csv")) == sorted(paths)
    assert all(p.parent == tmp_path / "out" for p in paths)


def test_labels_that_make_one_file_name_are_refused(rec, tmp_path):
    relabelled(rec, {"head_pose": "a/b", "eye_gaze": "a_b"})
    with pytest.raises(ValueError, match="distinct file names"):
        export_tables(rec, tmp_path, "csv", ["a/b", "a_b"])
