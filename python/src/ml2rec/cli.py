"""ml2rec command line: info."""

from __future__ import annotations

import argparse
import sys

from .reader import Recording


def cmd_info(args) -> int:
    rec = Recording(args.path)
    print(f"{rec.path}")
    for key, value in sorted(rec.file_tags.items()):
        print(f"  {key} = {value}")
    for s in rec.streams:
        print(f"  {s.stream_id:7} {s.label:18} {s.flavor:26} {rec.count(s.label)} records")
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(prog="ml2rec")
    sub = parser.add_subparsers(dest="command", required=True)
    p = sub.add_parser("info", help="list tags and streams")
    p.add_argument("path")
    p.set_defaults(func=cmd_info)
    args = parser.parse_args(argv)
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
