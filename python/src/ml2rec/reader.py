"""Reading ml2rec recordings.

A recording is one VRS file. Streams are found by their `label` stream tag; every data record's
metadata becomes a column, so `rec.table("eye_gaze")["tracker_timestamp_ns"]` is a numpy array.
All times are int64 nanoseconds on the headset's CLOCK_MONOTONIC unless a column says otherwise.
"""

from __future__ import annotations

from dataclasses import dataclass
from functools import cached_property
from pathlib import Path

import numpy as np
import pyvrs

from .timequery import TimeDomain, TimeQuery, index_at, interpolate_pairs
from .video import VideoDecoder


@dataclass(frozen=True)
class StreamInfo:
    stream_id: str
    flavor: str
    label: str
    tags: dict

    @property
    def is_video(self) -> bool:
        return self.stream_id.startswith("214-")

    @property
    def is_imu(self) -> bool:
        return self.stream_id.startswith("1202-")


def _column(values: list):
    first = values[0]
    if isinstance(first, tuple):
        return np.asarray(values, dtype=np.float64)
    if isinstance(first, list):
        rows = [np.asarray(v) for v in values]
        return np.stack(rows) if len({r.shape for r in rows}) == 1 else rows
    if isinstance(first, bool):
        return np.asarray(values, dtype=bool)
    if isinstance(first, (int, np.integer)):
        return np.asarray(values, dtype=np.int64)
    if isinstance(first, (float, np.floating)):
        return np.asarray(values, dtype=np.float64)
    return values


class Recording:
    def __init__(self, path: str | Path):
        self.path = Path(path)
        self._reader = pyvrs.SyncVRSReader(str(self.path))
        self._tables: dict[str, dict] = {}
        self._samples: dict[str, dict] = {}
        self._pairs: dict[TimeDomain, tuple[np.ndarray, np.ndarray]] = {}

    @cached_property
    def file_tags(self) -> dict:
        return dict(self._reader.file_tags)

    @cached_property
    def streams(self) -> list[StreamInfo]:
        out = []
        for sid in sorted(self._reader.stream_ids):
            tags = dict(self._reader.stream_tags[sid])
            info = self._reader.get_stream_info(sid)
            out.append(StreamInfo(sid, info.get("flavor", ""), tags.get("label", sid), tags))
        return out

    def stream(self, label: str) -> StreamInfo:
        for s in self.streams:
            if s.label == label:
                return s
        raise KeyError(f"no stream labelled {label!r}; have {[s.label for s in self.streams]}")

    def has(self, label: str) -> bool:
        return any(s.label == label for s in self.streams)

    def _records(self, label: str, record_type: str = "data"):
        sid = self.stream(label).stream_id
        return self._reader.filtered_by_fields(stream_ids={sid}, record_types={record_type})

    def configuration(self, label: str) -> dict:
        """The stream's latest configuration; values that arrive late come in a second record."""
        recs = self._records(label, "configuration")
        if len(recs) == 0:
            return {}
        last = recs[len(recs) - 1]
        return dict(last.metadata_blocks[0]) if len(last.metadata_blocks) > 0 else {}

    def count(self, label: str) -> int:
        """The number of data records, from the file's index."""
        return self._reader.get_records_count(self.stream(label).stream_id, pyvrs.RecordType.DATA)

    def table(self, label: str) -> dict:
        """Every data record's metadata as columns, plus `record_timestamp_s`."""
        if label in self._tables:
            return self._tables[label]
        times, rows = [], []
        for r in self._records(label):  # every step reads the record from the file
            times.append(r.timestamp)
            if len(r.metadata_blocks) > 0:
                rows.append(dict(r.metadata_blocks[0]))
        table: dict = {"record_timestamp_s": np.asarray(times)}
        if rows:
            for key in rows[0]:
                table[key] = _column([row.get(key) for row in rows])
        self._tables[label] = table
        return table

    def samples(self, label: str) -> dict:
        """The samples of an IMU stream as columns, one row per sample, in time order.

        A sample that the sensor gave a second time is there once; `table` has everything.
        """
        if label not in self._samples:
            out = self._unsorted_samples(label)
            if out:
                _, keep = np.unique(out["capture_mltime_ns"], return_index=True)
                out = {key: values[keep] for key, values in out.items()}
            self._samples[label] = out
        return self._samples[label]

    def _unsorted_samples(self, label: str) -> dict:
        """As `samples`, in the order of the file, with repeated ones."""
        t = self.table(label)
        if len(t["record_timestamp_s"]) == 0:
            return {}
        counts = [len(v) for v in t["capture_timestamp_ns"]]
        out = {"arrival_timestamp_ns": np.repeat(t["arrival_timestamp_ns"], counts)}
        for key, values in t.items():
            if key not in ("record_timestamp_s", "arrival_timestamp_ns"):
                out[key] = np.concatenate(values)
        return out

    def final_counts(self) -> dict[str, dict[str, int]]:
        """The core's counters at the last stats record: stream label -> counter -> value."""
        if not self.has("stats") or self.count("stats") == 0:
            return {}
        t = self.table("stats")
        keys = ("frames_in", "frames_written", "frames_dropped", "bytes_written")
        labels = self.configuration("stats")["stream_labels"]
        return {label: {k: int(t[k][-1][i]) for k in keys} for i, label in enumerate(labels)}

    # ---- Time -------------------------------------------------------------------------------

    def time_pairs(self, domain: TimeDomain) -> tuple[np.ndarray, np.ndarray]:
        """The recorded (monotonic, domain) times of a clock."""
        t = self.table(f"time_{domain.value}")
        return t["monotonic_timestamp_ns"], t["domain_timestamp_ns"]

    def to_monotonic(self, domain: TimeDomain, t_ns) -> np.ndarray:
        """Times of another clock on the recording's own."""
        mono, other = self._conversion_pairs(domain)
        return interpolate_pairs(other, mono, np.atleast_1d(t_ns))

    def from_monotonic(self, domain: TimeDomain, t_ns) -> np.ndarray:
        """Times of the recording on another clock."""
        mono, other = self._conversion_pairs(domain)
        return interpolate_pairs(mono, other, np.atleast_1d(t_ns))

    def _conversion_pairs(self, domain: TimeDomain) -> tuple[np.ndarray, np.ndarray]:
        if domain not in self._pairs:
            self._pairs[domain] = self._find_conversion_pairs(domain)
        return self._pairs[domain]

    def _find_conversion_pairs(self, domain: TimeDomain) -> tuple[np.ndarray, np.ndarray]:
        if domain is TimeDomain.MONOTONIC:
            return np.zeros(1, np.int64), np.zeros(1, np.int64)
        if domain is not TimeDomain.UNITY or not self.has("unity_frame"):
            return self.time_pairs(domain)
        t = self.table("unity_frame")
        mono = t.get("capture_timestamp_ns")
        if mono is None or len(mono) < 2:
            return self.time_pairs(domain)
        # One offset per recording: single Unity frames, the first above all, read the clock late.
        unity = np.rint(t["unity_realtime_s"] * 1e9).astype(np.int64)
        ends = mono[[0, -1]]
        return ends, ends + int(np.median(unity - mono))

    # ---- Video ------------------------------------------------------------------------------

    def video(self, label: str) -> VideoStream:
        return VideoStream(self, label)


class VideoStream:
    def __init__(self, rec: Recording, label: str):
        self._rec = rec
        self.label = label
        self.config = rec.configuration(label)
        self._records = rec._records(label)
        self.table = rec.table(label)
        self.timestamps_ns = self.table["capture_timestamp_ns"]
        self._decoder = VideoDecoder(
            self.config.get("image_codec_name", "H.265"),
            self.packet,
            self.table["image_key_frame_index"],
            self.config["image_width"],
            self.config["image_height"],
        )

    def __len__(self) -> int:
        return len(self._records)

    def packet(self, i: int) -> bytes:
        return np.asarray(self._records[i].image_blocks[0]).tobytes()

    def frame(self, i: int) -> np.ndarray:
        return self._decoder.frame(i)

    def index_at(self, t_ns: int, query: TimeQuery = TimeQuery.CLOSEST) -> int:
        return index_at(self.timestamps_ns, t_ns, query)

    def frame_at(self, t_ns: int, query: TimeQuery = TimeQuery.CLOSEST):
        i = self.index_at(t_ns, query)
        return (None, -1) if i < 0 else (self.frame(i), i)
