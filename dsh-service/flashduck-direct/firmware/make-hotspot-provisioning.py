#!/usr/bin/env python3
"""Create an NVS CSV for measured neck and optional leg servo calibration."""
import argparse
import csv
import sys
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="new directory for neck.csv")
    for name in ("left", "center", "right"):
        parser.add_argument(f"--{name}-us", required=True, type=int)
    leg_names = (("ll", "left leg"), ("rl", "right leg"),
                 ("lf", "left foot"), ("rf", "right foot"))
    for prefix, label in leg_names:
        for end in ("center", "zero", "full"):
            parser.add_argument(f"--{prefix}-{end}-us", type=int,
                                help=f"{label}: pulse at official {end} angle")
    args = parser.parse_args()
    low, high = sorted((args.left_us, args.right_us))
    if not (1000 <= low < args.center_us < high <= 2000 and high - low <= 250):
        parser.error("require neck 1000–2000 us, center strictly between endpoints, and span ≤250 us")
    legs = []
    for prefix, label in leg_names:
        values = [getattr(args, f"{prefix}_{end}_us") for end in ("center", "zero", "full")]
        supplied = sum(value is not None for value in values)
        if supplied not in (0, 3):
            parser.error(f"{label}: supply --{prefix}-center-us, --{prefix}-zero-us "
                         f"and --{prefix}-full-us together")
        if not supplied:
            continue
        center, zero, full = values
        a, b = sorted((zero, full))
        if not (500 <= a < center < b <= 2500):
            parser.error(f"{label}: require leg 500–2500 us and center strictly between "
                         "zero/full endpoints")
        legs.append((prefix, center, zero, full))
    if legs and len(legs) != len(leg_names):
        parser.error("supply leg calibration for all four joints or for none")

    # An existing path is deliberately refused, including directories/symlinks.
    try:
        args.output.mkdir(mode=0o700)
        with (args.output / "neck.csv").open("x", newline="", encoding="utf-8") as output:
            writer = csv.writer(output, lineterminator="\n")
            writer.writerow(("key", "type", "encoding", "value"))
            writer.writerow(("duck_direct", "namespace", "", ""))
            writer.writerows((f"{name}_us", "data", "u16", getattr(args, f"{name}_us"))
                             for name in ("center", "left", "right"))
            for prefix, center, zero, full in legs:
                writer.writerow((f"{prefix}_center_us", "data", "u16", center))
                writer.writerow((f"{prefix}_zero_us", "data", "u16", zero))
                writer.writerow((f"{prefix}_full_us", "data", "u16", full))
    except OSError as error:
        print(f"Cannot create calibration file: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
