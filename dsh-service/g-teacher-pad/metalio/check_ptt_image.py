#!/usr/bin/env python3
"""Verify the release bytes against the actual regular Metalio build manifest."""
import argparse
import hashlib
import json
import struct
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('build', type=Path)
parser.add_argument('output', type=Path)
parser.add_argument('--variant', choices=('bound', 'ptt'), default='bound')
args = parser.parse_args()
build, output = args.build, args.output
image = output.read_bytes()
manifest = json.loads((build / 'flasher_args.json').read_text())
assert manifest['extra_esptool_args']['chip'] == 'esp32s3'
assert manifest['flash_settings'] == {'flash_size': '16MB', 'flash_mode': 'dio', 'flash_freq': '80m'}
assert 0 < len(image) <= 16 * 1024**2
assert image[0] == 0xe9 and image[2:4] == bytes([2, 0x4f])
assert struct.unpack_from('<H', image, 12)[0] == 9  # ESP32-S3 chip ID
config = set((build.parent / 'sdkconfig').read_text().splitlines())
assert {'CONFIG_BOARD_TYPE_METALIO_E_INK_4=y',
        'CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="partitions/v1/16m.csv"'} <= config

part = manifest['partition-table']
partition_offset = int(part['offset'], 0)
assert partition_offset == 0x8000
raw = (build / part['file']).read_bytes()
partitions = {}
for pos in range(0, len(raw), 32):
    row = raw[pos:pos+32]
    if row[:2] != b'\xaaP':
        break
    _, kind, sub, start, size, label, flags = struct.unpack('<HBBII16sI', row)
    name = label.rstrip(b'\x00').decode('ascii')
    assert name not in partitions and not flags
    partitions[name] = (start, size, kind, sub)
assert raw[pos:pos+16] == b'\xeb\xeb' + b'\xff' * 14
assert raw[pos+16:pos+32] == hashlib.md5(raw[:pos]).digest()
assert partitions == {
    'nvs': (0x9000, 0x4000, 1, 2), 'otadata': (0xd000, 0x2000, 1, 0),
    'phy_init': (0xf000, 0x1000, 1, 1), 'model': (0x10000, 0x64000, 1, 0x82),
    'ota_0': (0x80000, 0x500000, 0, 0x10), 'ota_1': (0x580000, 0x500000, 0, 0x11),
    'resources': (0xa80000, 0x64000, 1, 0x82), 'font_data': (0xae4000, 0x500000, 1, 0x40),
    'coredump': (0xfe4000, 0x10000, 1, 3), 'gteacher_cfg': (0xff4000, 0xc000, 1, 2),
}

segments = {int(address, 0): name for address, name in manifest['flash_files'].items()}
assert set(segments) == {0, 0x8000, 0xd000, 0x10000, 0x80000, 0xa80000, 0xae4000}
assert len(image) <= partitions['gteacher_cfg'][0]  # no credential data in the public release
last = 0
for offset, filename in sorted(segments.items()):
    payload = (build / filename).read_bytes()
    end = offset + len(payload)
    assert offset >= last and end <= len(image), filename
    assert image[last:offset] == b'\xff' * (offset - last), filename
    actual = image[offset:end]
    if offset == 0 and payload != actual:
        # esptool merge_bin updates flash parameters and recomputes bootloader SHA-256.
        assert payload[:2] == actual[:2] and payload[4:-32] == actual[4:-32]
        assert actual[-32:] == hashlib.sha256(actual[:-32]).digest()
    else:
        assert actual == payload, filename
    matching = [name for name, (start, size, _, _) in partitions.items() if start == offset and len(payload) <= size]
    assert offset in (0, partition_offset) or len(matching) == 1, (hex(offset), filename)
    print(f'0x{offset:06x}: {len(payload):>8,} bytes; {filename}; {matching[0] if matching else "system"}')
    last = end
assert last == len(image)
app = (build / manifest['app']['file']).read_bytes()
assert int(manifest['app']['offset'], 0) == partitions['ota_0'][0] and app[0] == 0xe9
labels = ('G 老师', '玩小鸭', '我的项目', '家长设置',
          'POST /model-request/v1/responses HTTP/1.1', 'gteacher_cfg')
if args.variant == 'bound':
    labels += ('重播', '加载中', '赛博鸭绑定码', '获取绑定码', '绑定后，语音用量计入绑定账号。', 'identity_v1',
               'gt_binding', '/pi-api/api/devices/flashduck/pairing/', 'Authorization: FlashDuck ',
               'flashduck_device_not_bound', 'voice_billing_denied')
    for absent in ('mr_token', '未配置试用语音凭据'):
        assert absent.encode() not in app, absent
else:
    labels += ('按住 AI 键说话', '正在录音', '未配置试用语音凭据')
for label in labels:
    assert label.encode() in app, label
print(f'{manifest["app"]["file"]}: {len(app):,} bytes; SHA-256 {hashlib.sha256(app).hexdigest()}')
print(f'{output.name}: {len(image):,} bytes; SHA-256 {hashlib.sha256(image).hexdigest()}')
print(f'PASS ({args.variant}): board geometry, partition checksum, all flash segments, build markers, no credentials segment')
