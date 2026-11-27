#!/usr/bin/env python3
"""Run host-side C and calibration generator tests without a board or SDK."""
import csv
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile


FIRMWARE = Path(__file__).resolve().parents[1]
APP = FIRMWARE / "project" / "main"


def test_c(root):
    binary = root / "test_flashduck"
    subprocess.run([
        *shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall", "-Wextra", "-Werror",
        "-pedantic", "-I", str(APP), str(FIRMWARE / "tests" / "host.c"),
        str(APP / "direct_motion.c"), str(APP / "direct_mode.c"), "-o", str(binary),
    ], check=True)
    subprocess.run([str(binary)], check=True)


def test_provisioning(root):
    def generate(name, left, center, right):
        return subprocess.run([
            sys.executable, str(FIRMWARE / "make-hotspot-provisioning.py"), str(root / name),
            "--left-us", str(left), "--center-us", str(center), "--right-us", str(right),
        ], capture_output=True, text=True)

    for name, left, right in (("normal", 1400, 1600), ("reversed", 1600, 1400)):
        result = generate(name, left, 1500, right)
        assert result.returncode == 0, result.stderr
        with (root / name / "neck.csv").open(newline="", encoding="utf-8") as f:
            assert list(csv.reader(f)) == [
                ["key", "type", "encoding", "value"], ["duck_direct", "namespace", "", ""],
                ["center_us", "data", "u16", "1500"], ["left_us", "data", "u16", str(left)],
                ["right_us", "data", "u16", str(right)],
            ]
        assert generate(name, right, 1500, left).returncode != 0
    for left, center, right in ((999, 1000, 1100), (1850, 1900, 2001), (1250, 1400, 1501),
                                (1450, 1450, 1600), (1450, 1601, 1600)):
        assert generate("invalid", left, center, right).returncode != 0
        assert not (root / "invalid").exists()


def main():
    with tempfile.TemporaryDirectory(prefix="flashduck-test-") as temp:
        root = Path(temp)
        test_c(root)
        test_provisioning(root)
    subprocess.run([sys.executable, str(FIRMWARE / "tests" / "test-display.py")], check=True)
    print("PASS: hotspot credentials, mode transitions, motion bounds/interpolation, calibration and LCD tests")


if __name__ == "__main__":
    main()
