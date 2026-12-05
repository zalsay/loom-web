#!/usr/bin/env python3
"""Verify that the bound build removes only the stock Conversation menu item."""
import re
import subprocess
import sys
from pathlib import Path

from apply import PIN

SETTINGS = 'main/display/screen/settings_screen/settings_screen.cc'
CONVERSATION = ('kConversation', 'TabNameConversation')


def tabs(source):
    registry = re.search(r'\bkTabs\[\]\s*=\s*\{(.*?)\};', source, re.S)
    if not registry:
        raise ValueError('missing factory Settings tab registry')
    return re.findall(r'\{\s*SettingsTab::(\w+)\s*,\s*(\w+)\s*\}', registry[1])


def check(root):
    stock = subprocess.check_output(['git', '-C', str(root), 'show', f'{PIN}:{SETTINGS}'], text=True)
    factory_tabs = tabs(stock)
    if factory_tabs.count(CONVERSATION) != 1:
        raise ValueError('expected one stock Conversation entry at the pinned baseline')
    patched_tabs = tabs((root / SETTINGS).read_text(encoding='utf-8'))
    if any(tab == CONVERSATION[0] for tab, _ in patched_tabs):
        raise ValueError('stock Conversation entry is still registered')
    if patched_tabs != [tab for tab in factory_tabs if tab != CONVERSATION]:
        raise ValueError('the rest of the factory Settings menu changed')
    print(f'OK: removed only Conversation; all {len(patched_tabs)} other factory tabs remain in order.')


if __name__ == '__main__':
    if len(sys.argv) != 2:
        sys.exit(f'usage: {Path(sys.argv[0]).name} FIRMWARE_CHECKOUT')
    try:
        check(Path(sys.argv[1]).resolve(strict=True))
    except (OSError, ValueError, subprocess.CalledProcessError) as err:
        sys.exit(f'FAIL: {err}')
