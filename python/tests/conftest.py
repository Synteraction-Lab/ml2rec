import os
import subprocess
from pathlib import Path

import numpy as np
import pytest

REPO = Path(__file__).resolve().parents[2]
NATIVE_BUILD = Path(os.environ.get("ML2REC_NATIVE_BUILD", REPO / "native/build/host"))
WRITER = NATIVE_BUILD / "ml2rec_write_synthetic"


def without_world_changes(rec):
    """The recording as if `world` never changed: the synthetic one has one change (a recentre
    that moves nothing), around which poses in `world` are not interpolated."""
    t = rec.table("world_space")
    keep = np.asarray(t["kind"]) != 1
    rec._tables["world_space"] = {k: np.asarray(v)[keep] for k, v in t.items()}
    return rec


@pytest.fixture(scope="session")
def synthetic(tmp_path_factory):
    """A synthetic recording written by the native core: 3 s of gaze, head and two H.265 streams."""
    if not WRITER.exists():
        pytest.skip(f"build the native host target first ({WRITER} missing)")
    from synthetic_clips import write_packets

    d = tmp_path_factory.mktemp("synthetic")
    write_packets(d / "cv.bin", 90, gop=30)
    write_packets(d / "mr.bin", 90, gop=15)
    out = d / "synthetic.vrs"
    subprocess.run([WRITER, out, d / "cv.bin", "30", d / "mr.bin"], check=True, capture_output=True)
    return out
