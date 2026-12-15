#!/usr/bin/env python3
"""Run the CAM's actual C pairing JSON codec against the locked cJSON."""
import argparse
import ctypes
import json
import os
from pathlib import Path
import shlex
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent
SAMPLES = ('0123', '4567', '8901', '0000')


class Reply(ctypes.Structure):
    _fields_ = [('state', ctypes.c_int), ('code', ctypes.c_char * 5), ('ttl', ctypes.c_int)]


def wire_checks(codec):
    codec.direct_pairing_request_body.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
    codec.direct_pairing_request_body.restype = None
    codec.direct_pairing_parse.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.POINTER(Reply)]
    codec.direct_pairing_parse.restype = ctypes.c_bool
    demo_key = bytes(range(32))
    buf = ctypes.create_string_buffer(82)
    codec.direct_pairing_request_body(demo_key, buf)
    assert len(buf.value) == 81
    assert json.loads(buf.value) == {'device_key': demo_key.hex()}

    def parse(body, expected=None):
        if not isinstance(body, bytes):
            body = json.dumps(body).encode()
        reply = Reply(-1, b'TEST', -1)
        ok = codec.direct_pairing_parse(body, len(body), ctypes.byref(reply))
        if expected is None:
            assert not ok and (reply.state, reply.code, reply.ttl) == (-1, b'TEST', -1), body
        else:
            assert ok and (reply.state, reply.code, reply.ttl) == expected, body

    parse(b'{"data":{"state":"bound"}}', (1, b'', 0))
    parse(b'\t{"data":{"state":"unbound"}}\r\n', (0, b'', 0))
    for code in SAMPLES:
        for ttl in (1, 180):
            parse({'data': {'expires_in': ttl, 'code': code, 'state': 'pending'}}, (2, code.encode(), ttl))
    valid = b'{"data":{"state":"pending","code":"0123","expires_in":180}}'
    for body in (b'', b'null', b'{"data":null}', b'{"data":{"state":"unknown"}}', b'{"data":{"state":"bound","code":"0123"}}',
                 b'{"data":{"state":"bound"},"data":{"state":"unbound"}}', b'{"data":{"state":"bound","state":"bound"}}',
                 b'{"data":[{"state":"bound"}]}', b'{"data":{"state":"bound","extra":{"state":"bound"}}}',
                 valid + b'!', valid + b' ' * 256, valid + b'\x00', valid[:-1], valid.replace(b'180', b'181'), valid.replace(b'180', b'0'),
                 valid.replace(b'180', b'-1'), valid.replace(b'180', b'35.5'), valid.replace(b'180', b'"180"'),
                 valid.replace(b'"code":"0123"', b'"state":"pending"'), valid.replace(b'0123', b'012'),
                 valid.replace(b'0123', b'01234'), valid.replace(b'0123', b'012O'), valid.replace(b'0123', b'ABCD2345'),
                 valid.replace(b'0123', b' 123'), valid.replace(b'"0123"', b'123'), valid.replace(b'0123', '０１２３'.encode()),
                 valid.replace(b'0123', b'0123\\u0000'), valid.replace(b'0123', b'\\u0030123')):
        parse(body)


def worker_checks(tmp, cc, src, cjson):
    stubs = {
        'esp_err.h': '''#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef int esp_err_t;
enum { ESP_OK, ESP_ERR_NVS_NOT_FOUND, ESP_ERR_INVALID_STATE, ESP_ERR_INVALID_SIZE, ESP_ERR_NO_MEM };
''',
        'esp_crt_bundle.h': 'int esp_crt_bundle_attach(void *);',
        'esp_random.h': 'void esp_fill_random(void *, size_t);',
        'esp_timer.h': 'int64_t esp_timer_get_time(void);',
        'freertos/FreeRTOS.h': '''typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define taskENTER_CRITICAL(m) ((void)(m))
#define taskEXIT_CRITICAL(m) ((void)(m))
#define pdMS_TO_TICKS(ms) (ms)
#define pdPASS 1
''',
        'freertos/task.h': '''typedef int TaskHandle_t;
void vTaskDelay(int);
int xTaskCreate(void (*)(void *), const char *, int, void *, int, TaskHandle_t *);
''',
        'nvs.h': '''typedef int nvs_handle_t;
#define NVS_READWRITE 1
int nvs_open(const char *, int, nvs_handle_t *);
int nvs_get_blob(nvs_handle_t, const char *, void *, size_t *);
int nvs_set_blob(nvs_handle_t, const char *, const void *, size_t);
int nvs_commit(nvs_handle_t);
void nvs_close(nvs_handle_t);
''',
        'esp_http_client.h': '''enum { HTTP_EVENT_ON_HEADER, HTTP_METHOD_POST, HTTP_TRANSPORT_OVER_SSL };
typedef int esp_http_client_handle_t;
typedef struct { int event_id; const char *header_key, *header_value; void *user_data; } esp_http_client_event_t;
typedef struct {
    const char *url;
    int method, transport_type, timeout_ms, max_authorization_retries, buffer_size, buffer_size_tx;
    bool disable_auto_redirect;
    int (*crt_bundle_attach)(void *);
    int (*event_handler)(esp_http_client_event_t *);
    void *user_data;
} esp_http_client_config_t;
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *);
int esp_http_client_set_header(int, const char *, const char *);
int esp_http_client_open(int, int);
int esp_http_client_write(int, const char *, int);
int64_t esp_http_client_fetch_headers(int);
int esp_http_client_get_status_code(int);
int esp_http_client_read(int, char *, int);
int esp_http_client_is_complete_data_received(int);
void esp_http_client_cleanup(int);
''',
    }
    for name, contents in stubs.items():
        path = tmp / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(contents + '\n')
    exe = tmp / 'worker'
    subprocess.run([*cc, '-I', str(tmp), str(HERE / 'pairing-worker-host.c'), str(src / 'direct_pairing_wire.c'),
                    str(cjson / 'cJSON.c'), '-lm', '-o', str(exe)], check=True)
    for scenario in ('fresh', 'bound', 'pending', 'retry', 'reconnect', 'short-key', 'long-key', 'bad-key', 'commit-fail'):
        subprocess.run([str(exe), scenario], check=True)


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('--cjson', type=Path, required=True, help='path to the managed espressif__cjson directory')
    args = cli.parse_args()
    cjson = args.cjson / 'cJSON' if (args.cjson / 'cJSON').is_dir() else args.cjson
    src = HERE.parent / 'project' / 'main'
    cc = [*shlex.split(os.environ.get('CC', 'cc')), '-std=c11', '-Wall', '-Wextra', '-Werror', '-pedantic',
          '-I', str(cjson), '-I', str(src), '-I', str(src.parent / 'components/duck_agent_port/include')]
    with tempfile.TemporaryDirectory(prefix='flashduck-pairing-wire-') as tmp:
        lib = Path(tmp) / 'codec.so'
        subprocess.run([*cc, '-shared', '-fPIC', str(src / 'direct_pairing_wire.c'), str(cjson / 'cJSON.c'),
                        '-lm', '-o', str(lib)], check=True)
        wire_checks(ctypes.CDLL(str(lib)))
        print('PASS pairing codec: fixed-size device credential, all valid glyphs/states, strict bounded replies', flush=True)
        worker_checks(Path(tmp), cc, src, cjson)


if __name__ == '__main__':
    main()
