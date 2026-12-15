#!/usr/bin/env python3
"""Create an OFFLINE ESP-IDF NVS CSV for the dedicated duck_agent partition."""
import argparse
import base64
import binascii
import csv
import json
import time
import getpass
import os
from pathlib import Path
import re
import sys


def check_access(token, audience):
    # Not a signature check. Reject obvious mix-ups locally; only Auth/target service can grant access.
    if len(token) > 3072 or not re.fullmatch(r'[A-Za-z0-9_-]+\.[A-Za-z0-9_-]+\.[A-Za-z0-9_-]+', token):
        raise ValueError(f'expected compact user access token for {audience} (not a device or provider key)')
    def decode(segment):
        value = json.loads(base64.urlsafe_b64decode(segment + '=' * (-len(segment) % 4)).decode('utf-8'))
        if not isinstance(value, dict): raise ValueError()
        return value
    try:
        h, p, _ = token.split('.')
        header, claims = decode(h), decode(p)
        aud = claims.get('aud'); exp = claims.get('exp')
        ok = header.get('alg') == 'RS256' and (aud == audience or isinstance(aud, list) and audience in aud)
        ok = ok and type(exp) in (float, int) and exp > time.time()
    except (TypeError, ValueError, UnicodeError, binascii.Error):
        ok = False
    if not ok: raise ValueError(f'expected unexpired RS256 access token with {audience} audience')


def validate_wifi(ssid, psk):
    if not (1 <= len(ssid.encode('utf-8')) <= 32) or not ssid.isprintable():
        raise ValueError('SSID must contain 1–32 UTF-8 bytes of printable text')
    if not re.fullmatch(r'[\x20-\x7e]{8,63}', psk):
        raise ValueError('Wi-Fi password must contain 8–63 printable ASCII characters')
    return [('ssid', ssid), ('psk', psk)]


def validate(ssid, psk, edu_token=''):
    values = validate_wifi(ssid, psk)
    if edu_token:
        check_access(edu_token, 'edu-api')
        values.append(('edu_token', edu_token))
    return values


def write_config(path, values):
    path.mkdir(mode=0o700, exist_ok=False)
    fd = os.open(path / 'agent.csv', os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    with os.fdopen(fd, 'w', newline='', encoding='utf-8') as stream:
        w = csv.writer(stream, lineterminator='\n')
        w.writerow(['key', 'type', 'encoding', 'value'])
        w.writerow(['agent_cfg', 'namespace', '', ''])
        w.writerows([key, 'data', 'string', value] for key, value in values)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path, help='new private directory OUTSIDE the repository')
    parser.add_argument('--wifi-only', action='store_true', help='omit the optional edu-api access token')
    args = parser.parse_args()
    output = args.directory.expanduser().resolve()
    if not sys.stdin.isatty(): parser.error('use a local interactive terminal; do not put secrets in shell arguments')
    if Path(__file__).resolve().parents[3] in (output, *output.parents): parser.error('choose a directory outside this repository')
    os.umask(0o077)
    try:
        ssid, psk = input('Router SSID: '), getpass.getpass('Router Wi-Fi password: ')
        edu_token = '' if args.wifi_only else getpass.getpass('User access token [aud=edu-api; optional for listen and speak]: ')
        values = validate(ssid, psk, edu_token)
        write_config(output, values)
    except (ValueError, OSError) as error:
        parser.exit(1, f'Cannot create agent configuration: {error}\n')
    print('Created a private configuration only. No serial or network operation was performed.')


if __name__ == '__main__': main()
