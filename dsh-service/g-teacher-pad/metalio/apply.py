#!/usr/bin/env python3
"""Install or check the G Teacher PTT overlay in a regular E-Ink 4 checkout."""
import argparse
from pathlib import Path
import subprocess
import sys

PIN = 'd12f481f4a42420634bb56a928f3959a977367d4'
PATCHES = {
    'bound': 'g-teacher-bound.patch',
    'ptt': 'g-teacher-ptt.patch',  # Historical user-token trial; not the bound release.
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('firmware', type=Path, help='separate regular Metalio E-Ink 4 source tree')
    parser.add_argument('--check', action='store_true', help='preflight only; no writes')
    parser.add_argument('--variant', choices=PATCHES, default='bound')
    args = parser.parse_args()
    patch = Path(__file__).resolve().with_name(PATCHES[args.variant])
    root = args.firmware.resolve(strict=True)

    def git(*args):
        return subprocess.check_output(['git', '-C', str(root), *args], text=True).strip()

    if Path(git('rev-parse', '--show-toplevel')).resolve() != root or git('rev-parse', 'HEAD') != PIN:
        sys.exit(f'Refusing: expected the regular E-Ink 4 checkout root at {PIN}')
    # Preserve local edits to the files we own. Unrelated overlays need not be removed.
    paths = git('apply', '--numstat', str(patch))
    for row in paths.splitlines():
        name = row.split('\t', 2)[2]
        if git('status', '--porcelain', '--untracked-files=all', '--', name):
            sys.exit(f'Refusing to overwrite a modified path: {name}')
    git('apply', '--check', '--whitespace=error', str(patch))
    if args.check:
        print('OK: G Teacher launcher and PTT overlay applies cleanly (no changes)')
    else:
        git('apply', '--whitespace=error', str(patch))
        print('Installed G Teacher launcher and PTT in firmware source only; no build or flash performed.')


if __name__ == '__main__':
    try:
        main()
    except (OSError, subprocess.CalledProcessError) as e:
        sys.exit(str(e))
