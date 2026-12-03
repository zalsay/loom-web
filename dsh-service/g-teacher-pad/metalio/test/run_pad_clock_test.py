#!/usr/bin/env python3
"""Compile the Pad clock initialization and OTA time block with SDK/RTC stubs."""
import os
import shlex
import subprocess
import sys
import tempfile
from pathlib import Path


def between(source, first, next_one):
    start = source.index(first)
    return source[start:source.index(next_one, start)]


here = Path(__file__).resolve().parent
main = Path(sys.argv[1]).resolve() / 'main'
board = (main / 'boards/metalio-e-ink-4/periph/metalio_board_periph.cc').read_text()
ota = (main / 'ota.cc').read_text()
with tempfile.TemporaryDirectory(prefix='g-teacher-pad-clock-') as temp:
    work = Path(temp)
    (work / 'clock_init.inc').write_text(between(board, 'namespace {\n\nvoid OnPadSntpSync(',
                                                'void MetalioPeriph_InitCx25601n('))
    (work / 'clock_ota.inc').write_text(between(ota, '        has_server_time_ = false;',
                                               '\n    }\n    has_new_version_ = false;'))
    exe = work / 'clock_test'
    subprocess.run([*shlex.split(os.environ.get('CXX', 'clang++')), '-std=c++17', '-Wall', '-Wextra',
                    '-Werror', '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
                    '-DCONFIG_BOARD_TYPE_METALIO_E_INK_4=1', '-I', str(work),
                    str(here / 'pad_clock_test.cc'), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], cwd=work, check=True, timeout=10)
