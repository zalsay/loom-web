#!/usr/bin/env python3
"""Exercise the firmware's actual local output loop with a fake codec and PA."""
import os
import shlex
import subprocess
import sys
import tempfile
from pathlib import Path


here = Path(__file__).resolve().parent
main = Path(sys.argv[1]).resolve() / 'main'
audio = (main / 'audio/audio_service.cc').read_text()
codec = (main / 'audio/audio_codec.h').read_text()
power_dir = main / 'boards/common/power_policy'
power = (power_dir / 'power_policy.cc').read_text()
private = (power_dir / 'power_policy_priv.h').read_text()


def between(src, first, next_one):
    begin = src.index(first)
    return src[begin:src.index(next_one, begin)]


with tempfile.TemporaryDirectory(prefix='g-teacher-audio-power-') as temp:
    work = Path(temp)
    (work / 'audio_output.inc').write_text(
        '\n'.join(line for line in codec.splitlines() if line.startswith('#define AUDIO_CODEC_DMA_')) + '\n'
        + between(audio, 'constexpr int kLocalOutputChunk', 'constexpr size_t kLocalCaptureMaxSamples')
        + between(audio, 'bool AudioService::IsLocalPlaying()', 'void AudioService::CancelLocalPcmLocked()')
        + between(audio, 'void AudioService::AudioOutputTask()', 'void AudioService::OpusCodecTask()')
    )
    (work / 'power_policy.inc').write_text(
        'namespace pwr {\n' + between(private, 'enum class Mode', 'inline constexpr') + '}\n'
        + between(power, 'bool NeedHeld(PowerNeed n)', 'bool AnyFullNeed()')
        + between(power, 'bool DeviceWantsPa(DeviceState st)', 'bool NeedsHardNetActiveLocked()')
        + between(power, 'bool AllowsUserIdleStandbyLocked()', 'bool CanEnterAppIdleLocked()')
    )
    exe = work / 'test'
    subprocess.run([*shlex.split(os.environ.get('CXX', 'clang++')), '-std=c++17', '-O1', '-g',
                    '-Wall', '-Wextra', '-Werror', '-pthread', '-fsanitize=address,undefined',
                    '-fno-sanitize-recover=undefined', '-I', str(work), '-I', str(main),
                    '-I', str(power_dir), str(here / 'audio_power_test.cc'),
                    '-o', str(exe)], check=True, timeout=20)
    subprocess.run([str(exe)], cwd=work, check=True, timeout=12)
