"""Streams as tables in files that other tools read."""

from __future__ import annotations

import csv
from collections.abc import Sequence
from pathlib import Path

import numpy as np

from .reader import Recording


def flat_columns(table: dict) -> dict[str, np.ndarray | list]:
    """A table with one column per number: `focal_length_px` becomes `focal_length_px_0`, `_1`."""
    out = {}
    for name, values in table.items():
        if isinstance(values, np.ndarray) and values.ndim > 1:
            for k, column in enumerate(values.reshape(len(values), -1).T):
                out[f"{name}_{k}"] = column
        else:
            out[name] = values
    return out


def _write_csv(path: Path, table: dict) -> None:
    columns = flat_columns(table)
    with open(path, "w", newline="") as f:
        out = csv.writer(f)
        out.writerow(columns)
        values = [v.tolist() if isinstance(v, np.ndarray) else v for v in columns.values()]
        out.writerows(zip(*values, strict=True))


def _write_npz(path: Path, table: dict) -> None:
    np.savez_compressed(path, **{k: np.asarray(v) for k, v in table.items()})


def _write_parquet(path: Path, table: dict) -> None:
    try:
        import pyarrow as pa
        import pyarrow.parquet as pq
    except ImportError as e:
        raise ImportError("Parquet needs pyarrow: pip install 'ml2rec[parquet]'") from e
    pq.write_table(pa.table(flat_columns(table)), path)


WRITERS = {"csv": _write_csv, "npz": _write_npz, "parquet": _write_parquet}


def output_dir(path: str | Path) -> Path:
    """Where the tables of a recording go by default: `derived/tables` in its session folder, or
    the recording's own folder if it is not in one."""
    folder = Path(path).resolve().parent
    return folder / "derived" / "tables" if (folder / "session.json").exists() else folder


def export_tables(
    rec: Recording, out_dir: str | Path, fmt: str = "csv", streams: Sequence[str] | None = None
) -> list[Path]:
    """Writes one file per stream, with a row per sample, and returns the files.

    CSV and Parquet have one column per number, npz keeps vectors together. Pictures are left out.
    """
    out_dir = Path(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    paths = []
    for label in [s.label for s in rec.streams] if streams is None else streams:
        paths.append(out_dir / f"{label}.{fmt}")
        WRITERS[fmt](paths[-1], rec.samples(label))
    return paths
