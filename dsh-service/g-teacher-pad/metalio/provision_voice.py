#!/usr/bin/env python3
"""Build a private Metalio G Teacher NVS image. Does not contact the network or flash a device."""
import argparse
import csv
import getpass
import io
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import warnings

SIZE = 0xc000
ALIAS = re.compile(r'[A-Za-z0-9][A-Za-z0-9._-]{0,63}')
TOKEN = re.compile(r'[A-Za-z0-9._~+/-]+=*')


def build_image(alias, token):
    if not ALIAS.fullmatch(alias):
        raise ValueError('模型别名必须是 1–64 个 ASCII 字符，首字符为数字或字母。')
    # The IDF generator needs one free NVS page for the complete string plus its terminator.
    if len(token) > 3967 or not TOKEN.fullmatch(token):
        raise ValueError('请使用原始 model-request 用户 access token，最多 3967 字节，不含 Bearer 前缀或空白。')
    # The CSV and binary contain plaintext. Use a private scratch directory, never pass
    # the credential in subprocess arguments, and suppress generator logs on failure.
    with tempfile.TemporaryDirectory(prefix='pad-private-nvs-') as scratch:
        table = Path(scratch) / 'voice.csv'
        content = io.StringIO(newline='')
        csv.writer(content).writerows([
            ('key', 'type', 'encoding', 'value'),
            ('gteacher', 'namespace', '', ''),
            ('alias', 'data', 'string', alias),
            ('mr_token', 'data', 'string', token),
        ])
        table.write_text(content.getvalue(), encoding='ascii')
        result = subprocess.run([
            sys.executable, '-m', 'esp_idf_nvs_partition_gen', 'generate',
            table.name, 'voice.bin', hex(SIZE), '--version', '2',
        ], cwd=scratch, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=False)
        if result.returncode:
            raise ValueError('NVS 生成失败。请在当前 Python 环境安装 esp-idf-nvs-partition-gen。')
        image = (Path(scratch) / 'voice.bin').read_bytes()
    if len(image) != SIZE:
        raise ValueError('拒绝输出：NVS 镜像大小不符。')
    return image


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('output', type=Path, help='新文件，放在版本库以外的私有目录')
    args = cli.parse_args()
    if args.output.exists() or args.output.is_symlink():
        raise ValueError('输出文件已存在，不覆盖。')
    os.umask(0o077)
    # Never fall back to echoing a secret through redirected standard input.
    with warnings.catch_warnings():
        warnings.simplefilter('error', getpass.GetPassWarning)
        alias = input('已启用的 audio_model 别名: ')
        token = getpass.getpass('model-request access token（不回显）: ')
    image = build_image(alias, token)
    fd = os.open(args.output, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    with os.fdopen(fd, 'wb') as out:
        out.write(image)
    print('已生成 49152 字节私有配置（0xff4000，仅限本试用版），没有写设备。')


if __name__ == '__main__':
    try:
        main()
    except (ValueError, OSError, EOFError, getpass.GetPassWarning) as e:
        sys.exit(f'失败：{e}')
    except KeyboardInterrupt:
        sys.exit('已取消。')
