#!/usr/bin/env python3
"""Exercise the firmware's playback-only barge-in capture policy on the host."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

MAIN = Path(__file__).resolve().parents[1] / 'project' / 'main'
HARNESS = r'''
#include <assert.h>
#include <stdlib.h>
#include "direct_barge_capture.h"

#define FRAME 480u /* mixed 30 ms, 20 ms and short tail frames */
static int16_t pcm[FRAME];

static void fill(int16_t value)
{
    for (size_t i = 0; i < FRAME; ++i) pcm[i] = value;
}

static uint16_t read_sample(const uint8_t *wav, size_t i)
{
    return (uint16_t)(wav[44 + 2*i] | (uint16_t)wav[45 + 2*i] << 8);
}

static void assert_zero(const int16_t *history)
{
    for (size_t i = 0; i < DIRECT_BARGE_PREROLL_SAMPLES; ++i) assert(!history[i]);
}

static void trigger(direct_barge_capture_t *c, uint8_t *wav, int16_t signal)
{
    fill(signal);
    size_t sent = 0;
    while (sent + FRAME < DIRECT_BARGE_TRIGGER_SAMPLES) {
        assert(!direct_barge_capture_observe(c, pcm, FRAME, true, true));
        sent += FRAME;
    }
    const size_t last = DIRECT_BARGE_TRIGGER_SAMPLES - sent;
    assert(direct_barge_capture_observe(c, pcm, last, true, true));
    assert(c->voiced == DIRECT_BARGE_TRIGGER_SAMPLES);
    assert(!direct_barge_capture_observe(c, pcm, FRAME, true, true));
    assert(direct_barge_capture_begin(c, wav));
    assert(!direct_barge_capture_begin(c, wav));
}

int main(void)
{
    int16_t *history = calloc(DIRECT_BARGE_PREROLL_SAMPLES, sizeof(*history));
    uint8_t *wav = malloc(DUCK_ASR_WAV_SIZE);
    assert(history && wav);
    direct_barge_capture_t c;
    direct_barge_capture_init(&c, history);
    assert(!direct_barge_capture_begin(&c, wav));
    assert(direct_barge_capture_feed(&c, pcm, FRAME, true) == DIRECT_BARGE_DROP);

    /* Idle, prompts and waiting for the next stream chunk must not seed a
     * trigger; a nonaudible gap forgets both timing and stored samples. */
    fill(-77);
    for (int i = 0; i < 20; ++i) assert(!direct_barge_capture_observe(&c, pcm, FRAME, true, false));
    assert(!c.voiced && !c.buffered);
    assert_zero(history);
    for (int i = 0; i < 3; ++i) assert(!direct_barge_capture_observe(&c, pcm, FRAME, true, true));
    assert(c.voiced == 3 * FRAME);
    assert(!direct_barge_capture_observe(&c, pcm, FRAME, true, false));
    assert(!c.voiced && !c.buffered);
    assert_zero(history);
    assert(!direct_barge_capture_observe(&c, pcm, FRAME, true, true));
    assert(!direct_barge_capture_observe(&c, pcm, FRAME, false, true));
    assert(c.voiced == 0);
    assert(!direct_barge_capture_observe(&c, pcm, DIRECT_BARGE_MAX_FRAME_SAMPLES + 1, true, true));
    assert_zero(history);

    /* A 60 ms burst of residual echo must not become a 96 ms interruption
     * candidate merely because there is still audible speaker playback. */
    for (int i = 0; i < 3; ++i) assert(!direct_barge_capture_observe(&c, pcm, 320, true, true));
    for (int i = 0; i < 8; ++i) assert(!direct_barge_capture_observe(&c, pcm, 320, false, true));
    assert(!c.triggered && !c.voiced);
    direct_barge_capture_clear(&c);

    /* Force several ring rotations and a split frame; exact chronology of
     * the newest 320 ms, little endian samples and no duplicated trigger. */
    for (int i = 0; i < 19; ++i) {
        fill((int16_t)(i + 1));
        assert(!direct_barge_capture_observe(&c, pcm, FRAME, false, true));
    }
    memset(wav, 0xa5, DUCK_ASR_WAV_SIZE);
    trigger(&c, wav, -4321);
    assert(!memcmp(wav, "RIFF", 4) && !memcmp(wav+8, "WAVEfmt ", 8));
    assert(wav[24] == 0x80 && wav[25] == 0x3e && !memcmp(wav+36, "data", 4));
    assert(c.written == DIRECT_BARGE_PREROLL_SAMPLES && !c.buffered);
    assert_zero(history);
    size_t previous = 19*FRAME + DIRECT_BARGE_TRIGGER_SAMPLES - DIRECT_BARGE_PREROLL_SAMPLES;
    for (size_t i = 0; i < DIRECT_BARGE_PREROLL_SAMPLES; ++i, ++previous) {
        const uint16_t expected = previous < 19*FRAME ? (uint16_t)(previous/FRAME + 1) : (uint16_t)-4321;
        assert(read_sample(wav, i) == expected);
    }
    fill(14);
    for (size_t n = 0; n < DIRECT_BARGE_QUIET_SAMPLES / FRAME; ++n) {
        assert(direct_barge_capture_feed(&c, pcm, FRAME, false) == DIRECT_BARGE_KEEP);
    }
    assert(direct_barge_capture_feed(&c, pcm, DIRECT_BARGE_QUIET_SAMPLES % FRAME, false) == DIRECT_BARGE_READY);
    assert(c.written == DIRECT_BARGE_PREROLL_SAMPLES + DIRECT_BARGE_QUIET_SAMPLES);
    assert(direct_barge_capture_feed(&c, pcm, FRAME, true) == DIRECT_BARGE_DROP);
    for (size_t i = DIRECT_BARGE_PREROLL_SAMPLES; i < c.written; ++i) assert(read_sample(wav, i) == 14);
    for (size_t i = c.written; i < DUCK_ASR_SAMPLES; ++i) assert(!read_sample(wav, i));
    direct_barge_capture_clear(&c);
    assert(c.history == history && !c.wav && !c.triggered && !c.terminal);

    /* A pause shorter than the endpoint followed by speech resets the endpoint.
     * Filling the bounded WAV returns READY with the last frame truncated. */
    trigger(&c, wav, 55);
    assert(c.written == DIRECT_BARGE_TRIGGER_SAMPLES);
    fill(99);
    assert(direct_barge_capture_feed(&c, pcm, FRAME, false) == DIRECT_BARGE_KEEP);
    assert(c.quiet == FRAME);
    assert(direct_barge_capture_feed(&c, pcm, 320, true) == DIRECT_BARGE_KEEP);
    assert(!c.quiet);
    while (DUCK_ASR_SAMPLES - c.written > FRAME) {
        assert(direct_barge_capture_feed(&c, pcm, FRAME, true) == DIRECT_BARGE_KEEP);
    }
    assert(direct_barge_capture_feed(&c, pcm, FRAME, true) == DIRECT_BARGE_READY);
    assert(c.written == DUCK_ASR_SAMPLES && read_sample(wav, DUCK_ASR_SAMPLES-1) == 99);
    direct_barge_capture_clear(&c);
    trigger(&c, wav, 22);
    assert(direct_barge_capture_feed(&c, NULL, 320, true) == DIRECT_BARGE_DROP);
    direct_barge_capture_clear(&c);
    assert_zero(history);
    free(wav);
    free(history);
    puts("PASS: playback gate, VAD qualification, chronological pre-roll, endpoint, cancellation and bounded padded WAV");
    return 0;
}
'''

if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='direct-barge-capture-') as tmp:
        work = Path(tmp)
        src, exe = work / 'test.c', work / 'test'
        src.write_text(HARNESS)
        subprocess.run([
            *shlex.split(os.environ.get('CC', 'cc')),
            '-std=c11', '-Wall', '-Wextra', '-Werror', '-pedantic', '-g',
            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
            '-I', str(MAIN), str(src), '-o', str(exe),
        ], check=True)
        subprocess.run([str(exe)], check=True)
