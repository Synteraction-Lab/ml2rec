"""A file written by the native core reads correctly."""

import numpy as np

from ml2rec.reader import Recording


def test_streams_and_tags(synthetic):
    rec = Recording(synthetic)
    assert rec.file_tags["device_type"] == "MagicLeap2"
    labels = {s.label for s in rec.streams}
    assert {
        "unity_frame",
        "time_BOOTTIME",
        "time_REALTIME",
        "stats",
    } <= labels
    assert rec.stream("time_BOOTTIME").stream_id == "285-1"


def test_the_index_counts_every_record(synthetic):
    rec = Recording(synthetic)
    for s in rec.streams:
        assert rec.count(s.label) == len(rec.table(s.label)["record_timestamp_s"]) > 0


def test_time_pairs_convert_back(synthetic):
    rec = Recording(synthetic)
    mono, utc = rec.time_pairs("REALTIME")
    np.testing.assert_allclose(rec.to_monotonic("REALTIME", utc), mono, atol=1e3)
    np.testing.assert_allclose(rec.from_monotonic("REALTIME", mono), utc, atol=1e3)
