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
    parser.add_argument("--content-length-only", action="store_true",
                        help="Check exact status/start requests with a target-limited formatter")
    args = parser.parse_args()
    src = args.firmware.resolve() / "main/display/screen/home_screen"
    required = ("g_teacher_pairing_wire.h", "g_teacher_pairing_wire.cc")
    if not all((src / name).is_file() for name in required):
        parser.error(f"Pairing client sources not found under {src}")

    compiler = shlex.split(os.environ.get("CXX", "clang++"))
    stubs = HERE.parent / "dr01-test/stubs"
    with tempfile.TemporaryDirectory(prefix="pad-pairing-test-") as work:
        exe = Path(work) / "pairing-test"
        wire = src / required[1]
        if args.content_length_only:
            # Inject only the formatter boundary; the real request builder and wire I/O are unchanged.
            source = wire.read_text(encoding="utf-8")
            if source.count("std::snprintf(") != 1:
                raise ValueError("expected one pairing request-header formatter")
            wire = Path(work) / wire.name
            declaration = "#include <cstddef>\nint PairingTestNanoSnprintf(char*, std::size_t, const char*, ...);\n"
            wire.write_text(declaration + source.replace("std::snprintf(", "PairingTestNanoSnprintf("),
                            encoding="utf-8")
        subprocess.run([*compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror", "-pedantic", "-g",
                        "-fsanitize=address,undefined", "-I", str(src), "-I", str(stubs),
                        str(wire), str(HERE / "transport_test.cc"), "-o", str(exe)], check=True)
        scope = ["--content-length-only"] if args.content_length_only else []
        subprocess.run([str(exe), *scope], check=True)


if __name__ == "__main__":
    main()
