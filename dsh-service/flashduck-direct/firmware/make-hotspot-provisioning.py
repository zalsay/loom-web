#!/usr/bin/env python3
"""Create an NVS CSV for independently measured neck endpoints (no device I/O)."""
import argparse
import csv
import sys
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="new directory for neck.csv")
    for name in ("left", "center", "right"):
        parser.add_argument(f"--{name}-us", required=True, type=int)
    args = parser.parse_args()
    low, high = sorted((args.left_us, args.right_us))
    if not (1000 <= low < args.center_us < high <= 2000 and high - low <= 250):
        parser.error("require 1000–2000 us, center strictly between endpoints, and span ≤250 us")

    # An existing path is deliberately refused, including directories/symlinks.
    try:
        args.output.mkdir(mode=0o700)
        with (args.output / "neck.csv").open("x", newline="", encoding="utf-8") as output:
            writer = csv.writer(output, lineterminator="\n")
            writer.writerow(("key", "type", "encoding", "value"))
            writer.writerow(("duck_direct", "namespace", "", ""))
            writer.writerows((f"{name}_us", "data", "u16", getattr(args, f"{name}_us"))
                             for name in ("center", "left", "right"))
    except OSError as error:
        print(f"Cannot create calibration file: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
