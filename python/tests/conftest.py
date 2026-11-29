import os
import subprocess
from pathlib import Path

import pytest

REPO = Path(__file__).resolve().parents[2]
NATIVE_BUILD = Path(os.environ.get("ML2REC_NATIVE_BUILD", REPO / "native/build/host"))
WRITER = NATIVE_BUILD / "ml2rec_write_synthetic"


@pytest.fixture(scope="session")
def synthetic(tmp_path_factory):
    """A synthetic recording written by the native core: 3 s long."""
    if not WRITER.exists():
        pytest.skip(f"build the native host target first ({WRITER} missing)")
    out = tmp_path_factory.mktemp("synthetic") / "synthetic.vrs"
    subprocess.run([WRITER, out, "3"], check=True, capture_output=True)
    return out
