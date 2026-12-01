#!/usr/bin/env python3
"""Compare the actual patched desktop registries to both factory registries."""
import re
import subprocess
import sys
from pathlib import Path
from apply import PIN

HOME = 'main/display/screen/home_screen/home_screen.cc'
ICON = 'A:ic_app_home_teacher.spng'


def check(root):
    factory = subprocess.check_output(['git', '-C', str(root), 'show', f'{PIN}:{HOME}'], text=True)
    patched = (root / HOME).read_text(encoding='utf-8')
    targets = []
    for table in ('kApps', 'kSlashApps'):
        def entries(text):
            section = re.search(rf'const AppEntry {table}\[\]\s*=\s*\{{(.*?)\}};', text, re.S)
            if not section:
                raise ValueError(f'missing launcher table {table}')
            return re.findall(r'\{"([^"]+)",\s*([\w:]+),\s*([\w:]+)\}', section.group(1))
        before, after = entries(factory), entries(patched)
        if len(before) != 6 or len(after) != len(before):
            raise ValueError(f'{table}: launcher count changed')
        index = next(i for i, entry in enumerate(before) if entry[0] == ICON)
        if before[:index] + before[index+1:] != after[:index] + after[index+1:]:
            raise ValueError(f'{table}: another entry changed')
        if after[index][0] != ICON or after[index][2] == before[index][2]:
            raise ValueError(f'{table}: original icon was lost or still routes to the stock assistant')
        targets.append(after[index][1:])
    if targets[0] != targets[1]:
        raise ValueError('desktop styles route to different apps')
    print('OK: both factory launchers retain all six slots; only Baiwen’s tile opens the new page.')


if __name__ == '__main__':
    if len(sys.argv) != 2:
        sys.exit(f'usage: {Path(sys.argv[0]).name} FIRMWARE_CHECKOUT')
    try:
        check(Path(sys.argv[1]).resolve(strict=True))
    except (OSError, ValueError, subprocess.CalledProcessError) as err:
        sys.exit(f'FAIL: {err}')
