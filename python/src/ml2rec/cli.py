"""ml2rec command line: info, check, export, export-mp4, view, resolve."""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

from . import check as check_mod
from .export import WRITERS, export_tables, output_dir
from .gaze import UnsupportedError
from .mp4 import export_mp4
from .reader import Recording
from .resolver import ConfigError, estimates, parse, resolve
from .session import recording_files


def _open(args) -> Recording:
    rec = Recording(args.path)
    have = [s.label for s in rec.streams]
    missing = [label for label in args.streams or [] if label not in have]
    if missing:
        raise SystemExit(f"ml2rec: no stream {', '.join(missing)}; have {', '.join(have)}")
    return rec


def cmd_info(args) -> int:
    """`ml2rec info`: the file tags and every stream with its number of records."""
    rec = Recording(args.path)
    print(f"{rec.path}")
    for key, value in sorted(rec.file_tags.items()):
        print(f"  {key} = {value}")
    for s in rec.streams:
        print(f"  {s.stream_id:7} {s.label:18} {s.flavor:26} {rec.count(s.label)} records")
    return 0


def cmd_check(args) -> int:
    """`ml2rec check`: the worst status of the files checked, as the exit code."""
    thresholds = check_mod.load_thresholds(args.thresholds)
    folder = Path(args.path)
    paths = recording_files(folder) if folder.is_dir() else [folder]
    if not paths:
        print(f"FAIL  {args.path}\n  FAIL: no recording in the folder")
        return check_mod.LEVELS.index("FAIL")
    worst = 0
    for path in paths:
        if not path.exists():
            message = "FAIL: listed in session.json but missing"
            result = check_mod.CheckResult(str(path), "FAIL", thresholds["version"], [], [message])
            print(check_mod.format_result(result))
            worst = max(worst, check_mod.LEVELS.index("FAIL"))
            continue
        try:
            result = check_mod.check(path, thresholds, args.every_frame)
        except Exception as e:  # a file that cannot be read fails; it must not look like a warning
            message = f"FAIL: cannot be read: {e}"
            result = check_mod.CheckResult(str(path), "FAIL", thresholds["version"], [], [message])
        print(check_mod.format_result(result))
        out_dir = args.out or check_mod.output_dir(path)
        if out_dir:
            # A folder that went on after a sleep has a result for each of its files.
            result.write(Path(out_dir) / path.stem if len(paths) > 1 else out_dir)
        worst = max(worst, check_mod.LEVELS.index(result.status))
    return worst


def cmd_export(args) -> int:
    """`ml2rec export`: one table per stream; prints the files."""
    out_dir = args.out_dir or output_dir(args.path)
    for path in export_tables(_open(args), out_dir, args.format, args.streams):
        print(path)
    return 0


def cmd_export_mp4(args) -> int:
    """`ml2rec export-mp4`: an MP4 and a table of frame times per video; prints the files."""
    rec = _open(args)
    try:
        paths = export_mp4(rec, args.out_dir, args.streams, args.gaze)
    except UnsupportedError as e:
        raise SystemExit(f"ml2rec: {e}") from e
    for path in paths:
        print(path)
    return 0


def cmd_view(args) -> int:
    """`ml2rec view`: the recording in Rerun."""
    from .view import view

    rec = _open(args)
    view(rec, args.streams, args.subsample, args.skip_begin, args.skip_end, args.save)
    return 0


def cmd_resolve(args) -> int:
    """`ml2rec resolve`: what a configuration records; exits 2 with every mistake if it cannot."""
    text = sys.stdin.read() if args.config == "-" else Path(args.config).read_text()
    try:
        resolved = resolve(parse(text))
    except ConfigError as e:
        for line in e.errors:
            print(line, file=sys.stderr)
        return 2
    cost = estimates(resolved)
    if args.json:
        print(json.dumps(resolved | cost, indent=2))
        return 0

    def show(value) -> str:
        return value if isinstance(value, str) else json.dumps(value)

    session = {
        k: v for k, v in resolved.items() if k not in ("streams", "added", "outputs", "warnings")
    }
    print("session: " + ", ".join(f"{k}={show(v)}" for k, v in session.items()))
    added = {a["stream"]: a["reason"] for a in resolved["added"]}
    print("streams:")
    for label, options in resolved["streams"].items():
        given = ", ".join(f"{k}={show(v)}" for k, v in options.items())
        why = f"  (added: {added[label]})" if label in added else ""
        print(f"  {label}{': ' + given if given else ''}{why}")
    outputs = resolved["outputs"]
    print("outputs supported: " + (", ".join(outputs["supported"]) or "none"))
    for output, missing in outputs["unsupported"].items():
        print(f"outputs unsupported: {output} needs {', '.join(missing)}")
    print("permissions: " + (", ".join(cost["permissions"]) or "none"))
    print(
        f"about {cost['bytes_per_second'] / 1e6:.2f} MB/s and {cost['encoder_sessions']} encoder "
        "sessions (estimated from the registry)"
    )
    for warning in resolved["warnings"]:
        print(f"WARN: {warning}")
    return 0


def main(argv: list[str] | None = None) -> int:
    """Runs `ml2rec` with these arguments, or the process's; returns the exit code."""
    parser = argparse.ArgumentParser(prog="ml2rec")
    sub = parser.add_subparsers(dest="command", required=True)
    p = sub.add_parser("info", help="list tags and streams")
    p.add_argument("path")
    p.set_defaults(func=cmd_info)
    p = sub.add_parser("check", help="health check: exit 0 PASS, 1 WARN, 2 FAIL")
    p.add_argument("path", help="a recording, or a session folder: each of its files")
    p.add_argument("--thresholds", help="thresholds JSON (default: the packaged v2)")
    p.add_argument(
        "--out",
        help="where summary.json and drops.csv go (default: derived/check next to the recording, "
        "if it is in a session folder)",
    )
    p.add_argument("--every-frame", action="store_true", help="decode all video, not a sample")
    p.set_defaults(func=cmd_check)
    p = sub.add_parser("export", help="write each stream as a table")
    p.add_argument("path")
    p.add_argument(
        "out_dir",
        nargs="?",
        help="default: derived/tables next to the recording if it is in a session folder, else "
        "the recording's folder",
    )
    p.add_argument("--format", choices=sorted(WRITERS), default="csv")
    p.add_argument("--streams", nargs="+", help="default: all")
    p.set_defaults(func=cmd_export)
    p = sub.add_parser("export-mp4", help="write each video as an MP4 and a table of frame times")
    p.add_argument("path")
    p.add_argument("out_dir")
    p.add_argument("--streams", nargs="+", help="default: all videos")
    p.add_argument(
        "--gaze",
        action="store_true",
        help="draw the gaze point in (not yet verified on the headset); encodes the video again",
    )
    p.set_defaults(func=cmd_export_mp4)
    p = sub.add_parser("view", help="open the recording in Rerun")
    p.add_argument("path")
    p.add_argument("--streams", nargs="+", help="default: all")
    p.add_argument(
        "--subsample", type=int, default=1, help="keep every nth sample; video is kept whole"
    )
    p.add_argument("--skip-begin", type=float, default=0.0, help="seconds cut off the start")
    p.add_argument("--skip-end", type=float, default=0.0, help="seconds cut off the end")
    p.add_argument("--save", help="write an .rrd file instead of opening the viewer")
    p.set_defaults(func=cmd_view)
    p = sub.add_parser(
        "resolve", help="check a recording configuration: exit 0 if it can be recorded, else 2"
    )
    p.add_argument("config", help="a configuration JSON file, or - for standard input")
    p.add_argument("--json", action="store_true", help="print the whole resolved configuration")
    p.set_defaults(func=cmd_resolve)
    args = parser.parse_args(argv)
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
