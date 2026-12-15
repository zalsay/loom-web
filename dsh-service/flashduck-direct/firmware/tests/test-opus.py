#!/usr/bin/env python3
"""Compile the production Opus wrapper against the pinned SDK header and a strict fake."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
HARNESS = r'''
#include <assert.h>
#include <setjmp.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "freertos/semphr.h"
#include "freertos/idf_additions.h"
#include "direct_opus.h"
#include "esp_opus_enc.h"

static int handle, closes, frames;
static int input_size = 1920, scratch_size = 190;
static esp_audio_err_t geometry = ESP_AUDIO_ERR_OK;
static uint32_t bytes = 90;
static bool fail_process;
static bool fail_task, in_worker;
static unsigned creates, joins, sem_deletes;
static void (*pending)(void *);
static void *pending_arg;
static jmp_buf suspended;

SemaphoreHandle_t xSemaphoreCreateBinaryStatic(StaticSemaphore_t *storage){*storage=0; return storage;}
void vSemaphoreDelete(SemaphoreHandle_t sem){assert(sem && !pending); ++sem_deletes;}
int xSemaphoreGive(SemaphoreHandle_t sem){assert(in_worker && *sem==0); *sem=1; return 1;}
int xSemaphoreTake(SemaphoreHandle_t sem, unsigned timeout){
    assert(timeout==portMAX_DELAY && pending && !in_worker && *sem==0);
    in_worker=true;
    if(!setjmp(suspended)) pending(pending_arg);
    in_worker=false;
    assert(*sem==1); *sem=0; return pdTRUE;
}
void vTaskSuspend(void *task){assert(!task && in_worker); longjmp(suspended,1);}
unsigned uxTaskPriorityGet(void *task){assert(!task && !in_worker); return 3;}
unsigned uxTaskGetStackHighWaterMark(void *task){assert(!task && in_worker); return 12345;}
int xTaskCreateWithCaps(void (*fn)(void *),const char *name,unsigned bytes,void *arg,unsigned priority,void **task,unsigned caps){
    assert(!pending && !strcmp(name,"duck_opus") && bytes==40*1024 && priority==3);
    assert(caps==(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    if(fail_task) return 0;
    ++creates; pending=fn; pending_arg=arg; *task=&handle; return pdPASS;
}
void vTaskDeleteWithCaps(void *task){assert(!in_worker && pending && task==&handle); pending=NULL; pending_arg=NULL; ++joins;}

esp_audio_err_t esp_opus_enc_open(void *config, uint32_t len, void **out)
{
    const esp_opus_enc_config_t *cfg = config;
    assert(len == sizeof(*cfg));
    assert(cfg->sample_rate == 16000 && cfg->channel == 1 && cfg->bits_per_sample == 16);
    assert(cfg->frame_duration == ESP_OPUS_ENC_FRAME_DURATION_60_MS && cfg->bitrate == 12000);
    assert(cfg->application_mode == ESP_OPUS_ENC_APPLICATION_VOIP && cfg->complexity == 0);
    assert(!cfg->enable_fec && !cfg->enable_dtx && !cfg->enable_vbr);
    *out = &handle;
    return ESP_AUDIO_ERR_OK;
}

void esp_opus_enc_close(void *h) { assert(h == &handle); ++closes; }

esp_audio_err_t esp_opus_enc_get_frame_size(void *h, int *in, int *out)
{
    assert(h == &handle);
    *in = input_size;
    *out = scratch_size;
    return geometry;
}

esp_audio_err_t esp_opus_enc_process(void *h, esp_audio_enc_in_frame_t *in,
                                   esp_audio_enc_out_frame_t *out)
{
    assert(h == &handle && in->len == 1920 && out->len >= 190);
    if (fail_process) return ESP_AUDIO_ERR_FAIL;
    const int16_t *pcm = (const int16_t *)in->buffer;
    for (unsigned i = 0; i < 960; ++i)
        assert(pcm[i] == ((unsigned)frames * 960u + i < 64000u ? 42 : 0));
    memset(out->buffer, 0x5a, out->len);
    out->encoded_bytes = bytes;
    ++frames;
    return ESP_AUDIO_ERR_OK;
}

int main(void)
{
    duck_opus_t opus;
    static int16_t pcm[64000];
    for (size_t i = 0; i < 64000; ++i) pcm[i] = 42;
    uint8_t out[DUCK_OPUS_MAX_BYTES];
    assert(duck_opus_open(&opus));
    assert(duck_opus_encode(&opus, pcm, 64000, out, sizeof(out)) == 67 * 92);
    assert(frames == 67);
    for (unsigned i = 0; i < 67; ++i) {
        assert(out[i * 92] == 0 && out[i * 92 + 1] == 90);
        for (unsigned j = 2; j < 92; ++j) assert(out[i * 92 + j] == 0x5a);
    }
    frames = 0;
    assert(!duck_opus_encode(&opus, pcm, 64001, out, sizeof(out)) && frames == 0);
    assert(!duck_opus_encode(&opus, pcm, 960, out, 91));
    frames = 0; bytes = 128;
    assert(!duck_opus_encode(&opus, pcm, 960, out, sizeof(out)));
    frames = 0; bytes = 0;
    assert(!duck_opus_encode(&opus, pcm, 960, out, sizeof(out)));
    fail_process = true;
    assert(!duck_opus_encode(&opus, pcm, 960, out, sizeof(out)));
    duck_opus_close(&opus);
    duck_opus_close(&opus);
    assert(closes == 1 && !opus.encoder);
    scratch_size = 191;
    assert(!duck_opus_open(&opus) && !opus.encoder);
    scratch_size = 0;
    assert(!duck_opus_open(&opus) && !opus.encoder);
    scratch_size = 190; input_size = 960;
    assert(!duck_opus_open(&opus) && !opus.encoder);
    input_size = 1920; geometry = ESP_AUDIO_ERR_FAIL;
    assert(!duck_opus_open(&opus) && !opus.encoder);
    assert(closes == 5);
    geometry = ESP_AUDIO_ERR_OK; fail_process = false; bytes = 90; frames = 0;
    assert(duck_opus_encode_turn(pcm, 64000, out, sizeof(out)) == 67 * 92);
    assert(creates == 1 && joins == 1 && sem_deletes == 1 && frames == 67 && closes == 6);
    fail_process = true;
    assert(!duck_opus_encode_turn(pcm, 64000, out, sizeof(out)));
    assert(creates == 2 && joins == 2 && sem_deletes == 2 && closes == 7);
    fail_task = true;
    assert(!duck_opus_encode_turn(pcm, 64000, out, sizeof(out)));
    assert(creates == 2 && joins == 2 && sem_deletes == 3 && closes == 7);
    assert(!duck_opus_encode_turn(pcm, 64001, out, sizeof(out)) && sem_deletes == 3);
    return 0;
}
'''

with tempfile.TemporaryDirectory(prefix='flashduck-opus-test-') as root:
    tmp = Path(root)
    (tmp / 'test.c').write_text(HARNESS)
    (tmp / 'esp_log.h').write_text('#include <stdio.h>\n#define ESP_LOGW(tag, ...) do { (void)(tag); if (0) printf(__VA_ARGS__); } while (0)\n#define ESP_LOGI ESP_LOGW\n')
    (tmp / 'esp_heap_caps.h').write_text('#define MALLOC_CAP_SPIRAM 1u\n#define MALLOC_CAP_8BIT 2u\n')
    (tmp / 'freertos').mkdir()
    for name, text in {
        'FreeRTOS.h': '#pragma once\n#define pdPASS 1\n#define pdTRUE 1\n#define portMAX_DELAY (~0u)\n',
        'task.h': 'typedef void *TaskHandle_t; unsigned uxTaskPriorityGet(void*); unsigned uxTaskGetStackHighWaterMark(void*); void vTaskSuspend(void*);',
        'idf_additions.h': 'int xTaskCreateWithCaps(void(*)(void*), const char*, unsigned, void*, unsigned, void**, unsigned); void vTaskDeleteWithCaps(void*);',
        'semphr.h': '#include "FreeRTOS.h"\ntypedef int StaticSemaphore_t; typedef int *SemaphoreHandle_t; SemaphoreHandle_t xSemaphoreCreateBinaryStatic(StaticSemaphore_t*); int xSemaphoreTake(SemaphoreHandle_t,unsigned); int xSemaphoreGive(SemaphoreHandle_t); void vSemaphoreDelete(SemaphoreHandle_t);',
    }.items():
        (tmp / 'freertos' / name).write_text(text)
    main = ROOT / 'project/main'
    sdk = ROOT / 'project/managed_components/espressif__esp_audio_codec/include'
    binary = tmp / 'test'
    subprocess.run([*shlex.split(os.environ.get('CC', 'cc')), '-std=c11', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                    '-I', str(tmp), '-I', str(main), '-I', str(sdk), '-I', str(sdk / 'encoder'),
                    '-I', str(sdk / 'encoder/impl'), str(tmp / 'test.c'), str(main / 'direct_opus.c'),
                    '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True, timeout=10)
print('PASS: production Opus wrapper accepts 190-byte SDK scratch; preserves wire caps, framing and zero tail')
