"""Compares the format and the rates of two recordings.

    python tools/compare_recordings.py before.vrs after.vrs [--rate-tolerance 0.05] [--ignore TEXT]

Prints every difference in streams, tags, configurations and columns, then each stream's record
count and rate. Exits 1 if anything differs; counts are only printed, since recordings differ in
length.
"""

from __future__ import annotations

import argparse
import sys

import numpy as np

from ml2rec.reader import Recording

MIN_RECORDS_FOR_RATE = 10


def describe(path) -> tuple[dict[str, str], dict[str, tuple[int, float]]]:
    """The recording's format as flat key-value pairs, and each stream's (count, rate in Hz)."""
    rec = Recording(path)
    out = {f"file tag {k}": v for k, v in rec.file_tags.items() if not k.startswith("VRS")}
    rates = {}
    for s in rec.streams:
        out[f"{s.label}: id"] = s.stream_id
        out[f"{s.label}: flavor"] = s.flavor
        for k, v in s.tags.items():
            out[f"{s.label}: tag {k}"] = str(v)
        for k, v in rec.configuration(s.label).items():
            out[f"{s.label}: configuration {k}"] = str(np.asarray(v).tolist())
        table = rec.table(s.label)
        for k, v in table.items():
            column = np.asarray(v)
            out[f"{s.label}: column {k}"] = f"{column.dtype}{list(column.shape[1:])}"
        t = table["record_timestamp_s"]
        span = float(t[-1] - t[0]) if len(t) > 1 else 0.0
        rates[s.label] = (len(t), (len(t) - 1) / span if span > 0 else float("nan"))
    return out, rates


def compare(before, after, rate_tolerance: float = 0.05, ignore=()) -> list[str]:
    """Every difference between two descriptions, one line each."""
    a, rates_a = before
    b, rates_b = after
    out = []
    for key in sorted(a.keys() | b.keys()):
        if a.get(key) != b.get(key) and not any(text in key for text in ignore):
            out.append(f"{key}: {a.get(key, 'absent')} -> {b.get(key, 'absent')}")
    for label in sorted(rates_a.keys() & rates_b.keys()):
        (count_a, hz_a), (count_b, hz_b) = rates_a[label], rates_b[label]
        if min(count_a, count_b) < MIN_RECORDS_FOR_RATE:
            # Too few for a rate, but a stream that stopped recording is a difference.
            if (count_a == 0) != (count_b == 0):
                out.append(f"{label}: {count_a} records -> {count_b} records")
        elif abs(hz_b - hz_a) > rate_tolerance * hz_a:
            out.append(f"{label}: {hz_a:.2f} Hz -> {hz_b:.2f} Hz")
    return out


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("before")
    parser.add_argument("after")
    parser.add_argument("--rate-tolerance", type=float, default=0.05)
    parser.add_argument(
        "--ignore", action="append", default=[], help="skip differences whose name has this text"
    )
    args = parser.parse_args()
    recordings = [describe(p) for p in (args.before, args.after)]
    differences = compare(*recordings, args.rate_tolerance, args.ignore)
    for line in differences:
        print(line)
    rates = [r for _, r in recordings]
    for label in sorted(rates[0].keys() | rates[1].keys()):
        cells = [
            f"{r[label][0]} records, {r[label][1]:.2f} Hz" if label in r else "absent"
            for r in rates
        ]
        print(f"{label}: {cells[0]} -> {cells[1]}")
    print("same format and rates" if not differences else f"{len(differences)} differences")
    return 1 if differences else 0


if __name__ == "__main__":
    sys.exit(main())
