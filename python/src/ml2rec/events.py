"""What the app marked while it recorded."""

from __future__ import annotations

import json
from dataclasses import dataclass
from enum import IntEnum

from .reader import Recording


class EventKind(IntEnum):
    """The `kind` of an event record."""

    MARK = 0
    SPAN_BEGIN = 1
    SPAN_END = 2
    STATE = 3
    RECORDER = 4


@dataclass(frozen=True)
class Mark:
    """An instant: an app's mark, or a state or recorder event."""

    t_ns: int
    name: str
    payload: object
    """The JSON that the app passed, decoded; None without one."""


@dataclass(frozen=True)
class Span:
    """A span the app began, with its end if it ended."""

    begin_ns: int
    end_ns: int | None
    """None if the span was open when the recording stopped."""
    name: str
    payload: object
    end_payload: object


def marks(rec: Recording, name: str | None = None) -> list[Mark]:
    """The app's marks in time order, or those of one name."""
    return _single(rec, EventKind.MARK, name)


def states(rec: Recording) -> list[Mark]:
    """What happened to the app: `pause`, `resume`, `focus_lost`, `focus_gained`."""
    return _single(rec, EventKind.STATE, None)


def recorder_events(rec: Recording) -> list[Mark]:
    """What the recorder did, such as `camera_still_closing`: a stop did not wait for a camera."""
    return _single(rec, EventKind.RECORDER, None)


def spans(rec: Recording, name: str | None = None) -> list[Span]:
    """The app's spans in the order they began, or those of one name."""
    rows = _rows(rec)
    ends = {r["span_id"]: r for r in rows if r["kind"] == EventKind.SPAN_END}
    out = []
    for r in rows:
        if r["kind"] != EventKind.SPAN_BEGIN or name not in (None, r["name"]):
            continue
        end = ends.get(r["span_id"])
        out.append(
            Span(
                r["capture_timestamp_ns"],
                end["capture_timestamp_ns"] if end else None,
                r["name"],
                _payload(r),
                _payload(end) if end else None,
            )
        )
    return out


def _single(rec: Recording, kind: EventKind, name: str | None) -> list[Mark]:
    return [
        Mark(r["capture_timestamp_ns"], r["name"], _payload(r))
        for r in _rows(rec)
        if r["kind"] == kind and name in (None, r["name"])
    ]


def _rows(rec: Recording) -> list[dict]:
    if not rec.has("events") or rec.count("events") == 0:
        return []
    t = rec.table("events")
    keys = ("capture_timestamp_ns", "kind", "span_id", "name", "payload_json")
    return [
        {k: v if isinstance(v, str) else int(v) for k, v in zip(keys, row, strict=True)}
        for row in zip(*(t[k] for k in keys), strict=True)
    ]


def _payload(row: dict) -> object:
    return json.loads(row["payload_json"]) if row["payload_json"] else None
