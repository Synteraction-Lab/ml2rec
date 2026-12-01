"""ml2rec command line: info, check, export, view."""

from __future__ import annotations

import argparse
import sys

from . import check as check_mod
from .export import WRITERS, export_tables
from .reader import Recording


def cmd_info(args) -> int:
    rec = Recording(args.path)
    print(f"{rec.path}")
    for key, value in sorted(rec.file_tags.items()):
        print(f"  {key} = {value}")
    for s in rec.streams:
        print(f"  {s.stream_id:7} {s.label:18} {s.flavor:26} {rec.count(s.label)} records")
    return 0


def cmd_check(args) -> int:
    thresholds = check_mod.load_thresholds(args.thresholds)
    try:
        result = check_mod.check(args.path, thresholds, args.every_frame)
    except Exception as e:  # a file that cannot be read fails; it must not look like a warning
        message = f"FAIL: cannot be read: {e}"
        result = check_mod.CheckResult(args.path, "FAIL", thresholds["version"], [], [message])
    print(check_mod.format_result(result))
    out_dir = args.out or check_mod.output_dir(args.path)
    if out_dir:
        result.write(out_dir)
    return check_mod.LEVELS.index(result.status)


def cmd_export(args) -> int:
    for path in export_tables(Recording(args.path), args.out_dir, args.format, args.streams):
        print(path)
    return 0


def cmd_view(args) -> int:
    from .view import view

    view(args.path, max_frames=args.max_frames, save=args.save)
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(prog="ml2rec")
    sub = parser.add_subparsers(dest="command", required=True)
    p = sub.add_parser("info", help="list tags and streams")
    p.add_argument("path")
    p.set_defaults(func=cmd_info)
    p = sub.add_parser("check", help="health check: exit 0 PASS, 1 WARN, 2 FAIL")
    p.add_argument("path")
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
    p.add_argument("out_dir")
    p.add_argument("--format", choices=sorted(WRITERS), default="csv")
    p.add_argument("--streams", nargs="+", help="default: all")
    p.set_defaults(func=cmd_export)
    p = sub.add_parser("view", help="open the recording in Rerun")
    p.add_argument("path")
    p.add_argument("--max-frames", type=int, default=0, help="0 = all")
    p.add_argument("--save", help="write an .rrd file instead of spawning the viewer")
    p.set_defaults(func=cmd_view)
    args = parser.parse_args(argv)
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
