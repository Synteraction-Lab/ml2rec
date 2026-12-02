"""Raw copies of live frames against the recorded video, on the synthetic recording."""

import numpy as np
import pytest
from synthetic_clips import frame_with_code

from ml2rec.frame_accuracy import (
    counts_balance,
    match_raw_copies,
    nv12_to_rgb,
    presentation_time_mismatches,
    psnr,
    raw_copies,
    rgb_to_nv12,
)
from ml2rec.reader import Recording


def save_copy(folder, raw_ns: int, rgb: np.ndarray) -> None:
    h, w = rgb.shape[:2]
    rgb_to_nv12(rgb).tofile(folder / f"{raw_ns}_{w}x{h}.nv12")


@pytest.fixture
def rec(synthetic):
    return Recording(synthetic)


def test_nv12_round_trip():
    rgb = frame_with_code(5, 64, 32)
    assert psnr(nv12_to_rgb(rgb_to_nv12(rgb)), rgb) > 35


def test_copies_match_their_own_frames(rec, tmp_path):
    raw = rec.video("rgb_cv").table["raw_capture_timestamp_ns"]
    for i in (10, 40, 70):
        save_copy(tmp_path, int(raw[i]), frame_with_code(i, 640, 480))
    matches = match_raw_copies(rec, "rgb_cv", tmp_path)
    assert [m.index for m in matches] == [10, 40, 70]
    assert all(m.ok for m in matches), [(m.psnr_db, m.neighbour_psnr_db) for m in matches]


def test_a_copy_one_frame_off_fails(rec, tmp_path):
    raw = rec.video("rgb_cv").table["raw_capture_timestamp_ns"]
    save_copy(tmp_path, int(raw[40]), frame_with_code(41, 640, 480))
    [m] = match_raw_copies(rec, "rgb_cv", tmp_path)
    assert m.index == 40
    assert not m.ok


def test_a_copy_of_a_frame_not_recorded_fails(rec, tmp_path):
    save_copy(tmp_path, 12345, frame_with_code(0, 640, 480))
    [m] = match_raw_copies(rec, "rgb_cv", tmp_path)
    assert m.index == -1
    assert not m.ok


def test_reads_the_size_from_the_name(tmp_path):
    save_copy(tmp_path, 7, frame_with_code(0, 64, 32))
    [c] = raw_copies(tmp_path)
    assert (c.raw_capture_time_ns, c.width, c.height) == (7, 64, 32)
    assert c.rgb().shape == (32, 64, 3)


def test_presentation_times_and_counts(rec):
    mismatched, frames = presentation_time_mismatches(rec, "rgb_cv")
    assert (mismatched, frames) == (0, 90)
    ok, counts = counts_balance(rec, "rgb_cv")
    assert ok and counts["frames_written"] == 90
