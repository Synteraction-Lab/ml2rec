import pytest

from ml2rec.cli import main


def test_check_passes_a_good_recording(synthetic):
    assert main(["check", str(synthetic)]) == 0


@pytest.mark.parametrize("content", [b"not a recording", None])
def test_check_fails_a_file_it_cannot_read(tmp_path, content):
    path = tmp_path / "x.vrs"
    if content is not None:
        path.write_bytes(content)
    assert main(["check", str(path)]) == 2
