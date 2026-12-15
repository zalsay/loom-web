#!/usr/bin/env python3
"""Test the voice policy and grammar registration with a mocked ESP-SR API.
Pass --model srmodels.bin to validate the pinned model payloads and check the
actual vocabulary. This does not execute the target decoder or test acoustics.
"""
import argparse
import ctypes
import os
from pathlib import Path
import shlex
import struct
import subprocess
import tempfile
import zlib

MAIN = Path(__file__).resolve().parents[1] / 'project' / 'main'
C = r'''
#include <assert.h>
#include <string.h>
#include "direct_voice_policy.h"
#include "direct_voice_pack.h"

typedef struct {int command_id; const char *string;} esp_mn_phrase_t;
typedef struct {int num;} esp_mn_error_t;
typedef struct {int threshold_set, cleaned;} model_iface_data_t;
typedef struct {
    int (*set_det_threshold)(model_iface_data_t *, float);
    void (*clean)(model_iface_data_t *);
} esp_mn_iface_t;
enum {ESP_OK, ESP_FAIL};
enum {NONE, CLEAR_FAIL, WAKE_ADD_FAIL, CONFIG_ADD_FAIL, UP_ADD_FAIL, DOWN_ADD_FAIL, PAIR_ADD_FAIL,
      SCAN_ADD_FAIL, BAD_ID, BAD_TEXT, MISSING, EXTRA, UPDATE_FAIL};
static int failure, steps, slots;
static esp_mn_phrase_t list[7];
static int esp_mn_commands_clear(void) {
    assert(++steps == 1 && slots == 2);
    if (failure == CLEAR_FAIL) return ESP_FAIL;
    slots = 0;
    return ESP_OK;
}
static int esp_mn_commands_add(int id, const char *pinyin) {
    assert(++steps == slots + 2);
    const int ids[] = {318, 317, 319, 320, 321, 322};
    const char *pinyins[] = {"xiao ya xiao ya", "kai qi pei zhi mo shi", "zeng da yin liang", "jian xiao yin liang", "bang ding she bei", "lian jie yao kong qi"};
    assert(slots < 6 && id == ids[slots] && !strcmp(pinyin, pinyins[slots]));
    if (failure == WAKE_ADD_FAIL + slots) return ESP_FAIL;
    list[slots++] = (esp_mn_phrase_t){id, pinyin};
    if (slots == 6 && failure == EXTRA) list[slots++] = (esp_mn_phrase_t){316, "ei ai mo shi"};
    return ESP_OK;
}
static const esp_mn_phrase_t *esp_mn_commands_get_from_index(int i) {
    assert(++steps == i + 8);
    if (i == 1 && failure == BAD_ID) list[i].command_id = 315;
    if (i == 1 && failure == BAD_TEXT) list[i].string = "re dian mo shi";
    if (i == 1 && failure == MISSING) return NULL;
    return i < slots ? &list[i] : NULL;
}
static esp_mn_error_t *esp_mn_commands_update(void) {
    static esp_mn_error_t rejected = {1};
    assert(++steps == 15 && slots == 6);
    return failure == UPDATE_FAIL ? &rejected : NULL;
}
static int set_threshold(model_iface_data_t *model, float threshold) {
    assert(++steps == 16 && threshold == .10f);
    ++model->threshold_set;
    return 1;
}
static void clean(model_iface_data_t *model) {
    assert(++steps == 17 && model->threshold_set == 1);
    ++model->cleaned;
}

/* PRODUCTION_INSTALLER */

void check_install(void) {
    const esp_mn_iface_t mn = {.set_det_threshold = set_threshold, .clean = clean};
    const int expected_steps[] = {17, 1, 2, 3, 4, 5, 6, 7, 9, 9, 9, 14, 15};
    for (failure = NONE; failure <= UPDATE_FAIL; ++failure) {
        model_iface_data_t model = {0};
        steps = 0;
        slots = 2;
        assert(install_voice_commands(&mn, &model) == (failure == NONE));
        assert(steps == expected_steps[failure]);
        assert(model.cleaned == (failure == NONE));
    }
}
int accept_result(int active, int n, int id, int phrase_id, float p) {
    const int ids[] = {id, id, id, id, id};
    const int phrase_ids[] = {phrase_id, phrase_id, phrase_id, phrase_id, phrase_id};
    const float scores[] = {p, p, p, p, p};
    return direct_voice_match(active,n,ids,phrase_ids,scores);
}
void check_routes(void) {
    const int ids[] = {DIRECT_VOICE_WAKE_ID, DIRECT_VOICE_CONFIG_ID};
    const float both[] = {.5f, .3f}, only_config[] = {.08f, .2f};
    assert(direct_voice_match(true, 2, ids, ids, both) == DIRECT_VOICE_UNCERTAIN);
    assert(direct_voice_match(true, 2, ids, ids, only_config) == DIRECT_VOICE_CONFIG_ID);
    assert(!direct_voice_should_wake(DIRECT_VOICE_CONFIG_ID, false));
    assert(!direct_voice_should_wake(DIRECT_VOICE_NO_MATCH, false));
    assert(!direct_voice_should_wake(DIRECT_VOICE_WAKE_ID, true));
    assert(direct_voice_should_wake(DIRECT_VOICE_WAKE_ID, false));
    const int64_t deadline = DIRECT_VOICE_FOLLOWUP_US;
    direct_voice_followup_t f = {.start_by_us = deadline};
    assert(direct_voice_followup(&f, deadline-1, false, false, 0) == DIRECT_VOICE_KEEP && !f.frames);
    assert(direct_voice_followup(&f, deadline, true, true, DIRECT_VOICE_CONFIG_ID) == DIRECT_VOICE_DROP);
    assert(direct_voice_followup(&f, deadline-1, true, false, 0) == DIRECT_VOICE_KEEP && f.frames);
    assert(direct_voice_followup(&f, deadline+1, false, true, DIRECT_VOICE_CONFIG_ID) == DIRECT_VOICE_TO_CONFIG);
    f = (direct_voice_followup_t){.start_by_us = deadline};
    assert(direct_voice_followup(&f, 10, true, true, DIRECT_VOICE_WAKE_ID) == DIRECT_VOICE_DROP);
    const int control_ids[] = {DIRECT_VOICE_VOLUME_UP_ID, DIRECT_VOICE_VOLUME_DOWN_ID, DIRECT_VOICE_PAIR_ID, DIRECT_VOICE_CHROMECAST_ID};
    const direct_voice_route_t routes[] = {DIRECT_VOICE_VOLUME_UP, DIRECT_VOICE_VOLUME_DOWN, DIRECT_VOICE_PAIR, DIRECT_VOICE_CHROMECAST};
    assert(direct_voice_match(true, 2, control_ids, control_ids, both) == DIRECT_VOICE_UNCERTAIN);
    for (unsigned i = 0; i < sizeof(control_ids) / sizeof(control_ids[0]); ++i) {
        f = (direct_voice_followup_t){.start_by_us = deadline};
        assert(!direct_voice_should_wake(control_ids[i], false));
        assert(direct_voice_followup(&f, deadline, true, true, control_ids[i]) == DIRECT_VOICE_DROP);
        assert(direct_voice_followup(&f, 10, true, true, control_ids[i]) == routes[i]);
    }
    f = (direct_voice_followup_t){.start_by_us = deadline};
    assert(direct_voice_followup(&f, 10, true, true, DIRECT_VOICE_UNCERTAIN) == DIRECT_VOICE_DROP);
    for (int valid = 0; valid < 2; ++valid) {
        f = (direct_voice_followup_t){.start_by_us = deadline};
        assert(direct_voice_followup(&f, 10, true, valid, 0) == DIRECT_VOICE_KEEP);
        for (unsigned i=1; i<DIRECT_VOICE_END_QUIET_FRAMES; ++i)
            assert(direct_voice_followup(&f, 10, false, false, 0) == DIRECT_VOICE_KEEP);
        assert(direct_voice_followup(&f, 10, false, false, 0) ==
               (valid ? DIRECT_VOICE_TO_AI : DIRECT_VOICE_DROP));
    }
    f = (direct_voice_followup_t){.start_by_us = deadline};
    for (unsigned i=1; i<DIRECT_VOICE_MAX_CAPTURE_FRAMES; ++i)
        assert(direct_voice_followup(&f, 10, true, true, 0) == DIRECT_VOICE_KEEP);
    assert(direct_voice_followup(&f, 10, true, true, 0) == DIRECT_VOICE_DROP);
}
int check_frontend(void) {
    direct_voice_activity_t state = {0};
    int16_t raw[DIRECT_VOICE_FRAME_SAMPLES], filtered[DIRECT_VOICE_FRAME_SAMPLES];
    for (unsigned i=0; i<DIRECT_VOICE_FRAME_SAMPLES; ++i) raw[i]=15000;
    for (int frame=0; frame<8; ++frame) if (direct_voice_frontend(&state,raw,filtered)) return 0;
    if (raw[0]!=15000 || filtered[0]>1 || filtered[0]<-1) return 0;
    for (unsigned i=0; i<DIRECT_VOICE_FRAME_SAMPLES; ++i) raw[i]=i%2 ? INT16_MIN : INT16_MAX;
    for (int frame=1; frame<=DIRECT_VOICE_ACTIVE_FRAMES; ++frame)
        if (direct_voice_frontend(&state,raw,filtered) != (frame==DIRECT_VOICE_ACTIVE_FRAMES)) return 0;
    for (unsigned i=0; i<DIRECT_VOICE_FRAME_SAMPLES; ++i) raw[i]=0;
    for (int frame=1; frame<=DIRECT_VOICE_TAIL_FRAMES; ++frame)
        if (direct_voice_frontend(&state,raw,filtered) != (frame<DIRECT_VOICE_TAIL_FRAMES)) return 0;
    return 1;
}
const char *pinyin(unsigned i) { return direct_voice_commands[i].pinyin; }
const char *command_label(unsigned i) { return direct_voice_commands[i].label; }
int check_pack(const uint8_t *p,size_t n,direct_voice_crc32_t crc) {
    return direct_voice_pack_valid(p,n,crc);
}
'''


def run(tmp, image):
    src, lib = tmp/'voice.c', tmp/'voice.so'
    voice = (MAIN/'direct_voice.c').read_text()
    # This model's ESP-SR 2.6.2 clean hook crashes on the S3. Protect every
    # worker path, including the USB and playback transitions, from reuse.
    assert '->clean(wake)' not in voice, 'unsafe WakeNet9 clean call reintroduced'
    start = voice.index('static bool install_voice_commands(')
    install = voice[start:voice.index('static void discard_wav(', start)]
    src.write_text(C.replace('/* PRODUCTION_INSTALLER */', install))
    subprocess.run([*shlex.split(os.environ.get('CC', 'cc')), '-std=c11', '-Wall', '-Wextra', '-Werror',
                    '-pedantic', '-shared', '-fPIC', '-I', str(MAIN), str(src), '-o', str(lib)], check=True)
    m = ctypes.CDLL(str(lib))
    m.accept_result.argtypes = [ctypes.c_int]*4 + [ctypes.c_float]
    assert m.check_frontend() == 1, 'DC/impulse rejection, acoustic gate, or pause tail failed'
    for test in (m.check_install, m.check_routes):
        test.argtypes = []
        test.restype = None
        test()
    m.pinyin.argtypes = m.command_label.argtypes = [ctypes.c_uint]
    m.pinyin.restype = m.command_label.restype = ctypes.c_char_p
    phrases = [m.pinyin(i).decode() for i in range(6)]
    assert phrases == ['xiao ya xiao ya', 'kai qi pei zhi mo shi', 'zeng da yin liang', 'jian xiao yin liang', 'bang ding she bei', 'lian jie yao kong qi']
    assert [m.command_label(i).decode() for i in range(5)] == ['小鸭小鸭', '开启配置模式', '增大音量', '减小音量', '绑定设备']
    def result(n=1, cmd=317, phrase_id=None, score=.2, active=True):
        return m.accept_result(active, n, cmd, cmd if phrase_id is None else phrase_id, score)
    assert result(active=False, score=1.0) == 0
    for n in [0, 6, -1]: assert result(n=n) == 0
    assert result(n=5) == 317
    for cmd in [-1, 0, 1, 313, 314, 315, 316, 323]: assert result(cmd=cmd) == 0
    for cmd in (319, 320, 321, 322):
        assert result(cmd=cmd) == cmd
        assert result(cmd=cmd, active=False) == result(cmd=cmd, phrase_id=317) == 0
        assert result(cmd=cmd, score=.10) == -1
    for phrase_id in [-1, 0, 1, 314, 315, 316, 318]: assert result(phrase_id=phrase_id) == 0
    for p in [0, .0999, 1.01, float('nan'), float('-inf'), float('inf')]: assert result(score=p) == 0
    assert result(score=.10) == result(score=.1149) == -1
    assert result(score=.115) == 317 and result(cmd=318) == 318

    crc_fn = ctypes.CFUNCTYPE(ctypes.c_uint32,ctypes.c_uint32,ctypes.c_void_p,ctypes.c_uint32)
    crc = crc_fn(lambda state, addr, n: zlib.crc32(ctypes.string_at(addr,n), state))
    m.check_pack.argtypes = [ctypes.c_char_p,ctypes.c_size_t,crc_fn]
    def valid(data): return m.check_pack(data,len(data),crc)
    header_size = 4 + 3 * 36 + 9 * 40
    assert not valid(b'') and not valid(bytes(header_size)) and not valid(b'\xff'*4096)
    # Valid outer count with malformed field sizes must not read beyond the header.
    header = bytearray(header_size)
    struct.pack_into('<I32sI', header, 0, 3, b'wn9_xiaoyaxiaoya_tts2', 0xffffffff)
    assert not valid(bytes(header))
    struct.pack_into('<I', header, 36, 3)
    struct.pack_into('<32sII', header, 40, b'wn9_data', header_size, 0xffffffff)
    assert not valid(bytes(header))
    if image:
        original = image.read_bytes()
        assert valid(original), 'model bundle is not intact WakeNet9 + MN6-CN/FST from ESP-SR 2.6.2'
        assert not valid(struct.pack('<I', 2) + original[4:]), 'old model count must fail closed'
        # Verify every syllable the production grammar registers against the
        # actual Mandarin vocabulary inside the validated model image.
        pos = 4
        group_count, = struct.unpack_from('<I', original)
        vocab = set()
        wake_files = {}
        for _ in range(group_count):
            group, file_count = struct.unpack_from('<32sI', original, pos)
            pos += 36
            for _ in range(file_count):
                name, start, length = struct.unpack_from('<32sII', original, pos)
                pos += 40
                if group.rstrip(b'\0') == b'mn6_cn' and name.rstrip(b'\0') == b'vocab':
                    vocab = {line.split('\t')[0] for line in original[start:start+length].decode().splitlines()}
                if group.rstrip(b'\0') == b'wn9_xiaoyaxiaoya_tts2':
                    wake_files[name.rstrip(b'\0')] = (start, length)
        info, info_len = wake_files[b'_MODEL_INFO_']
        assert original[info:info+info_len].decode().split('_')[2] == '小鸭小鸭'
        weights, _ = wake_files[b'wn9_data']
        assert not valid(original[:weights] + bytes([original[weights]^1]) + original[weights+1:])
        missing = {'▁' + token for phrase in phrases for token in phrase.split()} - vocab
        assert not missing, f'pinyin missing from pinned mn6_cn vocabulary: {sorted(missing)}'
        assert not valid(original[:header_size-1]) and not valid(original[:-1])
        assert not valid(original[:-1] + bytes([original[-1]^1]))
    print('PASS: offline command grammar, score/activity gates, post-cue routing, silence and bounds; '
          'production registration and failure paths (mock ESP-SR); pack bounds' +
          ('; pinned model CRCs and all production pinyin syllables verified in mn6_cn vocabulary' if image else ''))


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--model', type=Path)
    with tempfile.TemporaryDirectory(prefix='flashduck-voice-test-') as temp:
        run(Path(temp), p.parse_args().model)
