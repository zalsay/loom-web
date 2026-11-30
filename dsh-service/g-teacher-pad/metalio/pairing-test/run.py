#!/usr/bin/env python3
"""Build and test the actual Pad pairing transport without network access."""

import argparse
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path, help="Root of the isolated firmware checkout")
    args = parser.parse_args()
    src = args.firmware.resolve() / "main/display/screen/home_screen"
    required = ("g_teacher_pairing_wire.h", "g_teacher_pairing_wire.cc")
    if not all((src / name).is_file() for name in required):
        parser.error(f"Pairing client sources not found under {src}")

    compiler = shlex.split(os.environ.get("CXX", "clang++"))
    stubs = HERE.parent / "dr01-test/stubs"
    with tempfile.TemporaryDirectory(prefix="pad-pairing-test-") as work:
        exe = Path(work) / "pairing-test"
        subprocess.run([*compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror", "-pedantic", "-g",
                        "-fsanitize=address,undefined", "-I", str(src), "-I", str(stubs),
                        str(src / required[1]), str(HERE / "transport_test.cc"), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    main()
