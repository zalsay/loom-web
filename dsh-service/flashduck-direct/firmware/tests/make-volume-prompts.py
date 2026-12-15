#!/usr/bin/env python3
"""Pack MiMo TTS default-voice WAVs into the firmware's offline volume prompts."""
import argparse
from pathlib import Path
import struct
import subprocess
import tempfile
import wave


PHRASES = ('五', '十五', '二十五', '三十五', '四十五', '五十五', '六十五', '七十五', '八十五', '九十五')
LEVELS = tuple(range(5, 96, 10))
RATE = 16000


def convert(src, dst):
    subprocess.run(['afconvert', '-f', 'WAVE', '-d', 'LEI16@16000', '-c', '1', src, dst], check=True)
    with wave.open(str(dst), 'rb') as wav:
        if (wav.getnchannels(), wav.getsampwidth(), wav.getframerate()) != (1, 2, RATE):
            raise ValueError(f'{src}: expected converted PCM16 mono at {RATE} Hz')
        pcm = wav.readframes(wav.getnframes())
    samples = struct.unpack(f'<{len(pcm)//2}h', pcm)
    audible = [i for i, sample in enumerate(samples) if abs(sample) >= 160]
    if not audible or max(map(abs, samples)) < 1024:
        raise ValueError(f'{src}: source is silent or too quiet')
    # Retain quiet consonants/ends while trimming idle audio.
    start = max(0, audible[0] - RATE // 20)
    end = min(len(samples), audible[-1] + 1 + RATE // 10)
    if not RATE <= end - start <= 3 * RATE:
        raise ValueError(f'{src}: trimmed prompt must last 1–3 seconds')
    return pcm[2*start:2*end]


def main():
    target = Path(__file__).resolve().parents[1] / 'project/main/direct_volume_prompts.pcm'
    parser = argparse.ArgumentParser(description=__doc__, epilog=(
        'Save each clip as <level>.wav, synthesized with mimo_default from the matching text: '
        + ' '.join(f'{level}:当前音量百分之{phrase}。' for level, phrase in zip(LEVELS, PHRASES))))
    parser.add_argument('wav_dir', type=Path)
    parser.add_argument('--output', type=Path, default=target)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='duck-volume-') as directory:
        clips = [convert(args.wav_dir / f'{level}.wav', Path(directory) / f'{level}.wav')
                 for level in LEVELS]
    if len(set(clips)) != len(LEVELS):
        raise ValueError('Duplicate volume clips')
    # Ten LE uint16 sample counts for 5%, 15%, ..., 95%, then signed LE PCM16.
    args.output.write_bytes(struct.pack(f'<{len(LEVELS)}H', *(len(clip)//2 for clip in clips)) + b''.join(clips))
    print(f'{args.output.name}: ' + ', '.join(f'{level}%={len(c)/(2*RATE):.2f}s' for level,c in zip(LEVELS,clips)))


if __name__ == '__main__':
    main()
