#!/usr/bin/env python3
"""Run the generated DuckClaw C loop, bus and local USB port adapter on a POSIX host.

Requires a C compiler, Python 3 and the pinned managed cJSON source. With an
out-of-tree IDF build, pass --cjson <project>/managed_components/espressif__cjson.
This test does not open a serial port or connect to any LLM. Dependencies are
never downloaded. No credentials, running hardware or ESP-IDF toolchain needed.
"""
import argparse
import hashlib
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

TESTS = Path(__file__).resolve().parent
PROJECT = TESTS.parent / 'project'
PORT = PROJECT / 'components' / 'duck_agent_port'
UPSTREAM = PORT / 'upstream' / 'main'
CJSON_HASHES = {'cJSON.c': '607e756460fa0de37d20a7a9181f2de29c97bfb7ce5a0e6c2f548243836cd852',
                'cJSON.h': '25b0145150d500498e4d209cec69c18c42cf818bffcc54690be3b895a2a16dee'}

DEFS = '''#pragma once
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
typedef int esp_err_t;
enum { ESP_OK=0, ESP_FAIL=-1, ESP_ERR_NO_MEM=0x101, ESP_ERR_INVALID_ARG,
       ESP_ERR_INVALID_STATE, ESP_ERR_INVALID_SIZE, ESP_ERR_NOT_SUPPORTED, ESP_ERR_TIMEOUT };
typedef uint32_t TickType_t;
typedef int BaseType_t;
typedef struct HostQueue *QueueHandle_t;
typedef unsigned int *EventGroupHandle_t;
#define portMAX_DELAY UINT32_MAX
#define pdTRUE 1
#define pdFALSE 0
#define pdPASS 1
#define pdMS_TO_TICKS(t) ((TickType_t)(t))
#define MALLOC_CAP_SPIRAM 2
static inline void host_log(const char *tag,const char *fmt,...) {(void)tag; (void)fmt;}
#define ESP_LOGI host_log
#define ESP_LOGW host_log
#define ESP_LOGE host_log
static inline int xPortGetCoreID(void){return 0;}
static inline const char *esp_err_to_name(esp_err_t rc){(void)rc;return "stub";}
uint64_t esp_timer_get_time(void);
void *heap_caps_calloc(size_t,size_t,unsigned);
size_t heap_caps_get_free_size(unsigned);
QueueHandle_t xQueueCreate(unsigned,size_t);
int xQueueSend(QueueHandle_t,const void *,TickType_t);
int xQueueReceive(QueueHandle_t,void *,TickType_t);
EventGroupHandle_t xEventGroupCreate(void);
unsigned xEventGroupSetBits(EventGroupHandle_t,unsigned);
unsigned xEventGroupWaitBits(EventGroupHandle_t,unsigned,int,int,TickType_t);
int xTaskCreatePinnedToCore(void (*)(void *),const char *,unsigned,void *,unsigned,void *,unsigned);
void vTaskDelete(void *);
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cjson', type=Path, default=PROJECT/'managed_components'/'espressif__cjson',
                        help='cJSON.c source directory or its managed component root')
    opts = parser.parse_args()
    cjson = opts.cjson.resolve()
    if not (cjson/'cJSON.c').is_file():
        cjson /= 'cJSON'
    for name, expected in CJSON_HASHES.items():
        f = cjson / name
        if not f.is_file():
            parser.error(f'Pinned cJSON 1.7.19~2 files unavailable: {f}. Set --cjson from a completed ESP-IDF build.')
        if hashlib.sha256(f.read_bytes()).hexdigest() != expected:
            parser.error(f'Refusing unreviewed {f}; supply espressif/cjson 1.7.19~2 from the lock file.')
    with tempfile.TemporaryDirectory(prefix='duckclaw-host-test-') as temp:
        tmp = Path(temp)
        gen = tmp/'generated'/'agent_loop.c'
        subprocess.run([sys.executable, str(PORT/'prepare_core.py'), str(UPSTREAM/'agent'/'agent_loop.c'), str(gen)], check=True)
        (tmp/'host_api.h').write_text(DEFS)
        headers = ['esp_err', 'esp_log', 'esp_random', 'esp_heap_caps', 'esp_timer',
                   'freertos/FreeRTOS', 'freertos/task', 'freertos/queue', 'freertos/event_groups']
        for name in headers:
            h = tmp / (name + '.h')
            h.parent.mkdir(exist_ok=True)
            h.write_text('#pragma once\n#include "host_api.h"\n')
        exe = tmp/'test_agent'
        subprocess.run([*shlex.split(os.environ.get('CC', 'cc')), '-std=c11', '-g', '-Wall', '-Wextra',
                        '-Werror=implicit-function-declaration', '-D_POSIX_C_SOURCE=200809L', '-pthread',
                        '-I', str(tmp), '-I', str(cjson), '-I', str(PORT/'include'), '-I', str(UPSTREAM),
                        str(gen), str(UPSTREAM/'bus'/'message_bus.c'), str(PORT/'port.c'), str(cjson/'cJSON.c'),
                        str(TESTS/'agent-loop-host'/'harness.c'), '-o', str(exe)], check=True)
        # A deadlocked queue or missing output is a failure, not a hung suite.
        subprocess.run([str(exe)], timeout=10, check=True)
        subprocess.run([str(exe), 'no-scratch-memory'], timeout=5, check=True)


if __name__ == '__main__':
    main()
