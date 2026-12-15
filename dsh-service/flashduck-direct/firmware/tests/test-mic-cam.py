#!/usr/bin/env python3
"""Host fault-injection tests of the production direct_mic.c, not a mic hardware test."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile

APP = Path(__file__).resolve().parents[1] / 'project' / 'main'
TYPES = '''#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
typedef int esp_err_t;
enum { ESP_OK, ESP_FAIL, ESP_ERR_INVALID_ARG, ESP_ERR_INVALID_STATE, ESP_ERR_TIMEOUT };
typedef void *i2s_chan_handle_t;
typedef struct {int id, role, dma_desc_num, dma_frame_num;} i2s_chan_config_t;
typedef struct {struct {int rate;} clk_cfg; struct {int bits, mode, slot_mask;} slot_cfg;
struct {int mclk,bclk,ws,dout,din;} gpio_cfg;} i2s_std_config_t;
enum { I2S_NUM_0=0, I2S_ROLE_MASTER=7, I2S_SLOT_MODE_MONO=3, I2S_DATA_BIT_WIDTH_32BIT=32,
       I2S_STD_SLOT_LEFT=1, I2S_GPIO_UNUSED=-1, GPIO_NUM_42=42,GPIO_NUM_41=41,GPIO_NUM_40=40 };
#define I2S_CHANNEL_DEFAULT_CONFIG(i,r) {.id=(i),.role=(r)}
#define I2S_STD_CLK_DEFAULT_CONFIG(n) {.rate=(n)}
#define I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(b,m) {.bits=(b),.mode=(m),.slot_mask=3}
int i2s_new_channel(const i2s_chan_config_t *,i2s_chan_handle_t *,i2s_chan_handle_t *);
int i2s_channel_init_std_mode(i2s_chan_handle_t,const i2s_std_config_t *);
int i2s_channel_enable(i2s_chan_handle_t); int i2s_channel_disable(i2s_chan_handle_t);
int i2s_del_channel(i2s_chan_handle_t); int64_t esp_timer_get_time(void);
int i2s_channel_read(i2s_chan_handle_t,void *,size_t,size_t *,uint32_t);
#define ESP_LOGE(...) ((void)0)
'''
HARNESS = '''#include "driver/i2s_std.h"
#include "direct_mic.h"
#include <assert.h>
#include <limits.h>
#include <string.h>
static int stub, stage, fault, read_mode, call;
static unsigned pos;
static int64_t now;
enum { NEWERR=1, INITERR, ENABLEERR, DISABLEERR, DELERR };
enum { NORMAL=0, PARTIAL, TIMEOUT, IOERROR, ALIGNERROR, SIZEERROR, EMPTY, LATE };
static const int32_t raw[] = { INT32_MIN,-134217728,-134213632,-4097,-4096,-1,0,1,4095,4096,134213632,134217728,INT32_MAX };
static const int16_t want[] = { -32767,-32767,-32767,-2,-1,-1,0,0,0,1,32767,32767,32767 };
#define NUM(a) (sizeof(a)/sizeof((a)[0]))
int64_t esp_timer_get_time(void){return now;}
int i2s_new_channel(const i2s_chan_config_t *c,i2s_chan_handle_t *tx,i2s_chan_handle_t *rx){
    assert(stage==0 && tx==NULL && rx && c->id==I2S_NUM_0 && c->role==I2S_ROLE_MASTER);
    assert(c->dma_desc_num==6 && c->dma_frame_num==240); if(fault==NEWERR)return ESP_FAIL;
    stage=1;*rx=&stub;return ESP_OK;
}
int i2s_channel_init_std_mode(i2s_chan_handle_t r,const i2s_std_config_t *c){
    assert(r==&stub && stage==1 && c->clk_cfg.rate==16000 && c->slot_cfg.bits==32);
    assert(c->slot_cfg.mode==I2S_SLOT_MODE_MONO && c->slot_cfg.slot_mask==I2S_STD_SLOT_LEFT);
    assert(c->gpio_cfg.bclk==42 && c->gpio_cfg.ws==40 && c->gpio_cfg.din==41);
    assert(c->gpio_cfg.dout==I2S_GPIO_UNUSED && c->gpio_cfg.mclk==I2S_GPIO_UNUSED);
    if(fault==INITERR)return ESP_FAIL;
    stage=2;return ESP_OK;
}
int i2s_channel_enable(i2s_chan_handle_t r){assert(r==&stub && stage==2);if(fault==ENABLEERR)return ESP_FAIL;stage=3;return ESP_OK;}
int i2s_channel_disable(i2s_chan_handle_t r){assert(r==&stub && stage==3);if(fault==DISABLEERR)return ESP_FAIL;stage=2;return ESP_OK;}
int i2s_del_channel(i2s_chan_handle_t r){assert(r==&stub && (stage==1 || stage==2));if(fault==DELERR)return ESP_FAIL;stage=0;return ESP_OK;}
int i2s_channel_read(i2s_chan_handle_t r,void *dest,size_t bytes,size_t *got,uint32_t wait_ms){
    assert(r==&stub && stage==3 && bytes<=120*sizeof(int32_t) && bytes>0 && bytes%4==0 && wait_ms<=50 && wait_ms>0);
    ++call; if(read_mode==TIMEOUT){now+=wait_ms*1000;*got=0;return ESP_ERR_TIMEOUT;}
    if(read_mode==LATE)now+=2000000;else ++now;
    if(call==2 && read_mode==IOERROR){*got=0;return ESP_FAIL;}
    if(read_mode==ALIGNERROR){*got=1;return ESP_OK;}if(read_mode==SIZEERROR){*got=bytes+4;return ESP_OK;}
    if(read_mode==EMPTY){*got=0;return ESP_OK;}
    *got=read_mode==PARTIAL && bytes>4 ? 4 : bytes;
    for(size_t i=0;i<*got/4;++i)((int32_t*)dest)[i]=raw[pos++%NUM(raw)];
    return (read_mode==PARTIAL && *got<bytes && call%2==0)?ESP_ERR_TIMEOUT:ESP_OK;
}
int main(void){
    int16_t buf[513];direct_mic_stop();assert(direct_mic_read(NULL,1)==ESP_ERR_INVALID_ARG);
    assert(direct_mic_read(buf,0)==ESP_ERR_INVALID_ARG);assert(direct_mic_read(buf,16001)==ESP_ERR_INVALID_ARG);
    memset(buf,0x55,sizeof(buf));assert(direct_mic_read(buf,NUM(buf))==ESP_ERR_INVALID_STATE);
    for(size_t i=0;i<NUM(buf);++i)assert(buf[i]==0);
    for(fault=NEWERR;fault<=ENABLEERR;++fault){assert(direct_mic_start()==ESP_FAIL && stage==0);direct_mic_stop();}
    fault=0;assert(direct_mic_start()==ESP_OK && stage==3);assert(direct_mic_start()==ESP_ERR_INVALID_STATE);
    for(read_mode=NORMAL; read_mode<=PARTIAL; ++read_mode){call=0;pos=0;assert(direct_mic_read(buf,NUM(buf))==ESP_OK && call>=5);
        for(size_t i=0;i<NUM(buf);++i)assert(buf[i]==want[i%NUM(want)]);}
    for(read_mode=TIMEOUT;read_mode<=LATE;++read_mode){int64_t start=now;call=0;memset(buf,0x55,sizeof(buf));assert(direct_mic_read(buf,NUM(buf))!=ESP_OK);
        for(size_t i=0;i<NUM(buf);++i)assert(buf[i]==0);
        if(read_mode==TIMEOUT){assert(now-start<234000 && call<8);}}
    fault=DISABLEERR;direct_mic_stop();assert(stage==3);fault=DELERR;direct_mic_stop();assert(stage==2);
    assert(direct_mic_start()==ESP_ERR_INVALID_STATE);fault=0;direct_mic_stop();assert(stage==0);direct_mic_stop();
    assert(direct_mic_start()==ESP_OK);direct_mic_stop();assert(stage==0);
}
'''


def main():
    with tempfile.TemporaryDirectory(prefix='flashduck-mic-test-') as tmp:
        root = Path(tmp)
        (root/'driver').mkdir()
        (root/'mic_stub.h').write_text(TYPES)
        for header in ('driver/i2s_std.h', 'esp_err.h', 'esp_timer.h', 'esp_log.h'):
            (root/header).write_text('#include "mic_stub.h"\n')
        (root/'check.c').write_text(HARNESS)
        exe = root/'check'
        subprocess.run([*shlex.split(os.environ.get('CC', 'cc')), '-std=c11', '-Wall', '-Wextra', '-Werror',
                        '-pedantic','-DCONFIG_IDF_TARGET_ESP32S3=1','-I',str(root),'-I',str(APP),
                        str(APP/'direct_mic.c'),str(root/'check.c'),'-o',str(exe)], check=True)
        subprocess.run([str(exe)], check=True, timeout=5)
    print('PASS: CAM RX routing/format, PCM conversion/clip, exact frame, bounded timeout and cleanup; no hardware')


if __name__ == '__main__':
    main()
