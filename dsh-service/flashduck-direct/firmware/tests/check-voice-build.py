#!/usr/bin/env python3
"""Check a completed ESP-IDF voice build offline, never open a serial port."""
import argparse
import hashlib
import json
import struct
from pathlib import Path


def require(ok, message):
    if not ok:
        raise ValueError(message)


def partition_rows(raw):
    rows = {}
    for pos in range(0, len(raw), 32):
        entry = raw[pos:pos + 32]
        if entry.startswith(b'\xeb\xeb'):
            require(hashlib.md5(raw[:pos]).digest() == entry[16:], 'bad partition table MD5')
            return rows
        magic, _type, _subtype, start, size, label, _flags = struct.unpack('<HBBII16sI', entry)
        require(magic == 0x50AA, 'missing partition entry/MD5')
        rows[label.rstrip(b'\x00').decode('ascii')] = (start, size)
    raise ValueError('missing partition table MD5')


def model_files(raw):
    # Espressif ESP-SR model/pack_model.py: count and variable-length model headers.
    count, = struct.unpack_from('<I', raw)
    require(count == 3, f'expected WakeNet9, Mandarin MN6 and its FST, found {count} model groups')
    pos = 4
    groups = {}
    ranges = []
    for _ in range(count):
        name, n = struct.unpack_from('<32sI', raw, pos)
        name = name.rstrip(b'\0').decode('ascii')
        require(name not in groups and 0 < n < 64, 'invalid model group')
        groups[name] = {}
        pos += 36
        for _ in range(n):
            filename, start, length = struct.unpack_from('<32sII', raw, pos)
            filename = filename.rstrip(b'\0').decode('ascii')
            require(length and start + length <= len(raw) and filename not in groups[name], 'invalid model file')
            ranges.append((start, start + length))
            groups[name][filename] = length
            pos += 40
    for start, end in sorted(ranges):
        require(start == pos, 'overlap or gap in packed model')
        pos = end
    require(pos == len(raw), 'unexpected bytes in model')
    return groups


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path, help='ESP-IDF build directory')
    root = parser.parse_args().build
    args = json.loads((root / 'flasher_args.json').read_text())
    require(args['extra_esptool_args']['chip'] == 'esp32s3', 'wrong target')
    files = {int(k, 0): root / v for k, v in args['flash_files'].items()}
    rows = partition_rows(files[0x8000].read_bytes())
    for label, expected in {'nvs': (0x9000, 0x6000), 'duck_keys': (0x10000, 0x6000),
                            'factory': (0x20000, 0x800000), 'model': (0x820000, 0x600000),
                            'duck_agent': (0xe20000, 0x6000)}.items():
        require(rows.get(label) == expected, f'{label} partition changed or missing')
    require(set(files) == {0, 0x8000, 0x20000, 0x820000}, 'invalid app/model file layout or unexpected writes')
    app = files[rows['factory'][0]].read_bytes()
    require(app[:1] == b'\xe9' and 0 < len(app) <= rows['factory'][1], 'invalid application image size or header')
    models = files[rows['model'][0]].read_bytes()
    require(0 < len(models) <= rows['model'][1], 'model partition overflow')
    groups = model_files(models)
    wake = 'wn9_xiaoyaxiaoya_tts2'
    require(set(groups) == {wake, 'mn6_cn', 'fst'}, 'wrong wake word, language or extra model selected')
    require(groups[wake] == {'_MODEL_INFO_': 44, 'wn9_data': 289638, 'wn9_index': 1200},
            'missing or incorrect pinned WakeNet9 assets')
    require({'_MODEL_INFO_', 'mn6_index', 'mn6_data', 'vocab'} == set(groups['mn6_cn']) and
            {'commands_cn.txt', 'commands_en.txt'} == set(groups['fst']),
            'missing pinned acoustic weights or packaged command-table assets')
    for label, data in [('app', app), ('model', models)]:
        print(f'{label} bytes={len(data)} sha256={hashlib.sha256(data).hexdigest()}')
    print('PASS: ESP32-S3 app + WakeNet9 小鸭小鸭 + Mandarin MN6/FST in flash manifest, previous user-data offsets preserved')


if __name__ == '__main__':
    main()
