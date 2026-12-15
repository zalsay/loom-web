#!/usr/bin/env python3
"""Build and exercise the pure G9N9N ATVV v1 helper on the host."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

MAIN = Path(__file__).resolve().parents[1] / 'project' / 'main'
HARNESS = r'''
#include <assert.h>
#include <string.h>
#include "direct_asr_wire.h"
#include "direct_chromecast_atvv.h"

static uint8_t guarded[DUCK_ASR_WAV_SIZE + 2];
static uint8_t reference[DUCK_ASR_WAV_SIZE];
static uint8_t *const wav = guarded + 1;
static direct_chromecast_atvv_audio_t audio;

#define PARSE(...) direct_chromecast_atvv_parse( \
    (const uint8_t[]){__VA_ARGS__}, sizeof((const uint8_t[]){__VA_ARGS__}))

static void check_truncated(uint8_t opcode, size_t min_length)
{
    for (size_t len = 1; len < min_length; ++len) {
        uint8_t frame[len];
        memset(frame, 0, sizeof frame);
        frame[0] = opcode;
        direct_chromecast_atvv_event_t event = direct_chromecast_atvv_parse(frame, len);
        assert(event.kind == DIRECT_CHROMECAST_ATVV_MALFORMED && event.opcode == opcode);
    }
}

static void check_control(void)
{
    const uint8_t get_caps[] = {0x0a, 0x01, 0x00, 0x00, 0x03, 0x03};
    assert(sizeof get_caps == DIRECT_CHROMECAST_ATVV_GET_CAPS_SIZE);
    assert(!memcmp(get_caps, direct_chromecast_atvv_get_caps, sizeof get_caps));

    direct_chromecast_atvv_event_t event = PARSE(0x0b, 0x01, 0, 2, 3, 0, 0xf7, 1, 0);
    assert(event.kind == DIRECT_CHROMECAST_ATVV_CAPS && event.opcode == 0x0b);
    assert(event.version == DIRECT_CHROMECAST_ATVV_VERSION_1_0);
    assert(event.codecs == DIRECT_CHROMECAST_ATVV_CODEC_IMA_16K);
    assert(event.interaction == 3 && event.frame_bytes == 247);
    event = PARSE(0x0b, 0x01, 0, 2, 3, 0, 0xa0, 0, 0);
    assert(event.kind == DIRECT_CHROMECAST_ATVV_CAPS && event.frame_bytes == 160);
    event = PARSE(0x0b, 0x01, 0, 0, 2, 0, 0, 0, 0);
    assert(event.kind == DIRECT_CHROMECAST_ATVV_CAPS && event.frame_bytes == 120);
    assert(event.codecs == 2 && event.interaction == 3);
    event = PARSE(0x0b, 0x01, 0, 0, 2, 0, 3);
    assert(event.kind == DIRECT_CHROMECAST_ATVV_CAPS && event.frame_bytes == 3);
    assert(event.codecs == 0 && event.interaction == 2); /* Not the legacy layout. */
    event = PARSE(0x0b, 0, 4, 1, 0, 2, 1);
    assert(event.kind == DIRECT_CHROMECAST_ATVV_CAPS);
    assert(event.version == 4 && event.codecs == 1 && event.frame_bytes == 513);

    event = PARSE(0x04, 0x03, 0x02, 0x11);
    assert(event.kind == DIRECT_CHROMECAST_ATVV_START);
    assert(event.trigger == DIRECT_CHROMECAST_ATVV_TRIGGER_PHYSICAL);
    assert(event.codec == DIRECT_CHROMECAST_ATVV_CODEC_IMA_16K && event.sid == 0x11);
    event = PARSE(0x04, 0x00, 0x02, 0x00);
    assert(event.kind == DIRECT_CHROMECAST_ATVV_START);
    assert(event.trigger == DIRECT_CHROMECAST_ATVV_TRIGGER_HOST && event.sid == 0);
    event = PARSE(0x00, 0x02);
    assert(event.kind == DIRECT_CHROMECAST_ATVV_STOP && event.has_stop_reason);
    assert(event.stop_reason == 2 && event.sid == 0);
    event = PARSE(0);
    assert(event.kind == DIRECT_CHROMECAST_ATVV_STOP && !event.has_stop_reason);
    assert(PARSE(0x08).kind == DIRECT_CHROMECAST_ATVV_SEARCH);
    assert(PARSE(0x0c).kind == DIRECT_CHROMECAST_ATVV_REFUSED);
    event = PARSE(0x0a, 2, 0, 0, 0xff, 0x80, 12);
    assert(event.kind == DIRECT_CHROMECAST_ATVV_SYNC && event.predictor == -128 && event.index == 12);
    event = PARSE(0x0a, 2, 0, 0, 0x80, 0, 255);
    assert(event.kind == DIRECT_CHROMECAST_ATVV_SYNC && event.predictor == INT16_MIN && event.index == 255);
    event = PARSE(0x0a, 2, 0, 0, 0x7f, 0xff, 0);
    assert(event.kind == DIRECT_CHROMECAST_ATVV_SYNC && event.predictor == INT16_MAX && event.index == 0);
    check_truncated(0x04, 4);
    check_truncated(0x0a, 7);
    check_truncated(0x0b, 7);
    assert(PARSE(0x99).kind == DIRECT_CHROMECAST_ATVV_UNKNOWN);
    assert(direct_chromecast_atvv_parse(NULL, 9).kind == DIRECT_CHROMECAST_ATVV_UNKNOWN);
    assert(direct_chromecast_atvv_parse(get_caps, 0).kind == DIRECT_CHROMECAST_ATVV_UNKNOWN);
}

static void begin(size_t frame_bytes)
{
    memset(guarded, 0xa5, sizeof guarded);
    assert(direct_chromecast_atvv_begin(&audio, wav, DUCK_ASR_WAV_SIZE, frame_bytes));
    assert(direct_chromecast_atvv_samples(&audio) == 0);
}

static void check_padding(size_t samples)
{
    assert(direct_chromecast_atvv_finish(&audio) == samples);
    assert(direct_chromecast_atvv_samples(&audio) == samples);
    assert(guarded[0] == 0xa5 && guarded[sizeof guarded - 1] == 0xa5);
    const uint8_t header[44] = {
        82, 73, 70, 70, 0x24, 0xf4, 1, 0, 87, 65, 86, 69, 102, 109, 116, 32,
        16, 0, 0, 0, 1, 0, 1, 0, 128, 62, 0, 0, 0, 125, 0, 0, 2, 0, 16, 0,
        100, 97, 116, 97, 0, 0xf4, 1, 0,
    };
    assert(!memcmp(wav, header, sizeof header));
    for (size_t i = sizeof header + 2 * samples; i < DUCK_ASR_WAV_SIZE; ++i) assert(wav[i] == 0);
}

static void check_known_samples(void)
{
    const uint8_t bytes[] = {0x17, 0x8f};
    const uint8_t expected[] = {1, 0, 12, 0, 10, 0, 241, 255};
    begin(2);
    assert(!direct_chromecast_atvv_begin(&audio, wav, DUCK_ASR_WAV_SIZE, 0));
    assert(!direct_chromecast_atvv_begin(&audio, wav, DUCK_ASR_WAV_SIZE, 513));
    assert(!direct_chromecast_atvv_begin(&audio, wav, DUCK_ASR_WAV_SIZE - 1, 1));
    assert(!direct_chromecast_atvv_begin(&audio, NULL, DUCK_ASR_WAV_SIZE, 1));
    assert(!direct_chromecast_atvv_begin(NULL, wav, DUCK_ASR_WAV_SIZE, 1));
    assert(direct_chromecast_atvv_feed(&audio, bytes, 1) == 0);
    assert(wav[44] == 0xa5);
    assert(direct_chromecast_atvv_feed(&audio, bytes + 1, 1) == 4);
    check_padding(4);
    assert(!memcmp(wav + 44, expected, sizeof expected));
    assert(direct_chromecast_atvv_feed(&audio, bytes, sizeof bytes) == 4); /* Late packet. */
    assert(direct_chromecast_atvv_finish(&audio) == 4);
    assert(wav[52] == 0);

    begin(1);
    direct_chromecast_atvv_sync(&audio, 32760, 255);
    const uint8_t positive[] = {0x77};
    assert(direct_chromecast_atvv_feed(&audio, positive, 1) == 2);
    assert(!memcmp(wav + 44, (const uint8_t[]){0xff, 0x7f, 0xff, 0x7f}, 4));
    direct_chromecast_atvv_sync(&audio, -32760, 88);
    const uint8_t negative[] = {0xff};
    assert(direct_chromecast_atvv_feed(&audio, negative, 1) == 4);
    assert(!memcmp(wav + 48, (const uint8_t[]){0, 0x80, 0, 0x80}, 4));
    check_padding(4);
}

static void check_sync(void)
{
    const uint8_t silent[4] = {0};
    begin(2);
    assert(direct_chromecast_atvv_feed(&audio, silent, 1) == 0);
    direct_chromecast_atvv_sync(&audio, -128, 0);
    assert(direct_chromecast_atvv_feed(&audio, silent, 4) == 8);
    check_padding(10); /* Final one-byte ADPCM fragment is two samples, not a whole frame. */
    const uint8_t after_sync[] = {128, 255, 128, 255, 128, 255, 128, 255, 128, 255, 128, 255};
    assert(!memcmp(wav + 44, (const uint8_t[8]){0}, 8));
    assert(!memcmp(wav + 52, after_sync, sizeof after_sync));

    begin(512);
    assert(direct_chromecast_atvv_feed(&audio, silent, 1) == 0);
    direct_chromecast_atvv_sync(&audio, -128, 0);
    check_padding(2); /* Sync does not retroactively affect the final partial frame. */
    assert(!memcmp(wav + 44, (const uint8_t[4]){0}, 4));
}

static void check_fragmentation(void)
{
    uint8_t bytes[5 * 128];
    for (size_t i = 0; i < sizeof bytes; ++i) bytes[i] = (uint8_t)(i ^ (i >> 3));
    begin(247); /* JieLi reports 247 bytes but notifies in 128-byte chunks. */
    for (size_t i = 0; i < sizeof bytes; i += 128) {
        assert(direct_chromecast_atvv_feed(&audio, bytes + i, 128) == ((i + 128) / 247) * 494);
    }
    check_padding(sizeof bytes * 2);
    memcpy(reference, wav, sizeof reference);
    begin(247);
    assert(direct_chromecast_atvv_feed(&audio, bytes, sizeof bytes) == 988);
    check_padding(sizeof bytes * 2);
    assert(!memcmp(reference, wav, sizeof reference));
}

static void check_limit(void)
{
    static uint8_t packet[32768];
    memset(packet, 0x17, sizeof packet);
    begin(247);
    assert(direct_chromecast_atvv_feed(&audio, packet, sizeof packet) == DUCK_ASR_SAMPLES);
    assert(direct_chromecast_atvv_feed(&audio, packet, sizeof packet) == DUCK_ASR_SAMPLES);
    check_padding(DUCK_ASR_SAMPLES);
    assert(wav[DUCK_ASR_WAV_SIZE - 2] == 0xff && wav[DUCK_ASR_WAV_SIZE - 1] == 0x7f);
    begin(1);
    check_padding(0); /* Empty stream after previous nonempty stream. */
    assert(direct_chromecast_atvv_samples(NULL) == 0);
    assert(direct_chromecast_atvv_feed(NULL, packet, sizeof packet) == 0);
    assert(direct_chromecast_atvv_finish(NULL) == 0);
}

int main(void)
{
    check_control();
    check_known_samples();
    check_sync();
    check_fragmentation();
    check_limit();
    puts("PASS: ATVV control, IMA PCM, notification reassembly, sync, bounds and WAV padding");
    return 0;
}
'''

if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='direct-chromecast-atvv-') as tmp:
        work = Path(tmp)
        src, exe = work / 'test.c', work / 'test'
        src.write_text(HARNESS)
        subprocess.run([
            *shlex.split(os.environ.get('CC', 'cc')),
            '-std=c11', '-Wall', '-Wextra', '-Werror', '-pedantic', '-g',
            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
            '-I', str(MAIN), str(src), str(MAIN / 'direct_chromecast_atvv.c'), '-o', str(exe),
        ], check=True)
        subprocess.run([str(exe)], check=True)
