#!/usr/bin/env python3
"""Connected dog audio on a host: mock IDF clocks and DMA, not physical wiring."""
import os
from pathlib import Path
import runpy
import shlex
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
MAIN = ROOT / 'project/main'
PDM = '''#pragma once
#include "direct_mic.h"
enum { ESP_OK, ESP_FAIL, ESP_ERR_INVALID_ARG, ESP_ERR_INVALID_STATE, ESP_ERR_TIMEOUT };
typedef void *i2s_chan_handle_t;
typedef struct { int id,role,dma_desc_num,dma_frame_num; } i2s_chan_config_t;
typedef struct { struct { int rate,dn_sample_mode; } clk_cfg; struct { int bits,slots; } slot_cfg;
                 struct { int clk,din; } gpio_cfg; } i2s_pdm_rx_config_t;
enum { I2S_NUM_0=0,I2S_ROLE_MASTER=1,I2S_SLOT_MODE_STEREO=2,I2S_DATA_BIT_WIDTH_16BIT=16,
       I2S_PDM_DSR_16S=128,GPIO_NUM_42=42,GPIO_NUM_14=14 };
#define I2S_CHANNEL_DEFAULT_CONFIG(i,r) {.id=i,.role=r}
#define I2S_PDM_RX_CLK_DEFAULT_CONFIG(n) {.rate=n}
#define I2S_PDM_RX_SLOT_PCM_FMT_DEFAULT_CONFIG(b,m) {.bits=b,.slots=m}
#define ESP_LOGE(...) ((void)0)
'''
CHECK = '''#include <assert.h>
#include "driver/i2s_pdm.h"
static int stage,fail,mode;
static unsigned pos;
static int64_t now;
int64_t esp_timer_get_time(void){return now;}
int i2s_new_channel(const i2s_chan_config_t *c,void **tx,void **out){
    assert(!stage && !tx && out && c->id==0 && c->role==1 && c->dma_desc_num==6 && c->dma_frame_num==256);
    if(fail==1)return ESP_FAIL;
    stage=1;*out=&stage;return ESP_OK;
}
int i2s_channel_init_pdm_rx_mode(void *h,const i2s_pdm_rx_config_t *c){
    assert(h==&stage && stage==1 && c->clk_cfg.rate==16000 && c->clk_cfg.dn_sample_mode==128);
    assert(c->slot_cfg.bits==16 && c->slot_cfg.slots==2 && c->gpio_cfg.clk==42 && c->gpio_cfg.din==14);
    if(fail==2)return ESP_FAIL;
    stage=2;return ESP_OK;
}
int i2s_channel_enable(void *h){assert(h==&stage && stage==2);if(fail==3)return ESP_FAIL;stage=3;return ESP_OK;}
int i2s_channel_disable(void *h){assert(h==&stage && stage==3);if(fail==4)return ESP_FAIL;stage=2;return ESP_OK;}
int i2s_del_channel(void *h){assert(h==&stage && (stage==1 || stage==2));if(fail==5)return ESP_FAIL;stage=0;return ESP_OK;}
int i2s_channel_read(void *h,void *buf,size_t n,size_t *got,uint32_t wait){
    assert(h==&stage && stage==3 && n && n<=512 && n%4==0 && wait>0 && wait<=50);
    if(mode==1){now+=wait*1000;*got=0;return ESP_ERR_TIMEOUT;}
    if(mode==2){*got=2;return ESP_OK;}
    if(mode==3 && pos)return ESP_FAIL;
    if(mode==4){*got=0;return ESP_OK;}
    if(mode==5){*got=n+4;return ESP_OK;}
    if(mode==6)now+=2000000;
    static const int16_t raw[]={-32768,-4095,0,1,4095,32767};
    int16_t (*frames)[2]=buf;
    *got=n>64 ? 64 : n;
    for(size_t i=0;i<*got/4;i++){frames[i][0]=raw[pos++%6];frames[i][1]=777;}
    return *got<n ? ESP_ERR_TIMEOUT : ESP_OK;
}
#include "dog_mic.c"
int main(void){
    int16_t pcm[513];
    assert(direct_mic_read(NULL,1)==ESP_ERR_INVALID_ARG && direct_mic_read(pcm,0)==ESP_ERR_INVALID_ARG);
    assert(direct_mic_read(pcm,16001)==ESP_ERR_INVALID_ARG && direct_mic_read(pcm,513)==ESP_ERR_INVALID_STATE);
    for(fail=1;fail<=3;fail++)assert(direct_mic_start()==ESP_FAIL && direct_mic_released());
    fail=0;assert(direct_mic_start()==ESP_OK && direct_mic_start()==ESP_ERR_INVALID_STATE);
    assert(direct_mic_read(pcm,513)==ESP_OK);
    const int16_t want[]={-32768,-32760,0,8,32760,32767};
    for(int i=0;i<513;i++)assert(pcm[i]==want[i%6]);
    for(mode=1;mode<=6;mode++){
        pos=0;memset(pcm,1,sizeof(pcm));assert(direct_mic_read(pcm,513)!=ESP_OK);
        for(int i=0;i<513;i++)assert(!pcm[i]);
        if(mode==1)assert(now>=232000 && now<=233000);
    }
    fail=4;direct_mic_stop();assert(!direct_mic_released());
    fail=5;direct_mic_stop();assert(!direct_mic_released());
    fail=0;direct_mic_stop();direct_mic_stop();assert(direct_mic_released());
}
'''


def test_mic():
    with tempfile.TemporaryDirectory() as tmp:
        d = Path(tmp)
        (d/'driver').mkdir()
        for name in ('esp_log.h', 'esp_timer.h'):
            (d/name).touch()
        (d/'esp_err.h').write_text('typedef int esp_err_t;\n')
        (d/'driver/i2s_pdm.h').write_text(PDM)
        (d/'check.c').write_text(CHECK)
        subprocess.run([*shlex.split(os.getenv('CC','cc')), '-std=c11', '-Wall', '-Wextra', '-Werror',
                        '-DWOODEN_DOG_CONNECTED=1', '-DCONFIG_IDF_TARGET_ESP32S3=1', '-I', tmp,
                        '-I', MAIN, '-I', ROOT/'wooden-dog/main', d/'check.c', '-o', d/'check'], check=True)
        subprocess.run([d/'check'], check=True, timeout=5)
    print('PASS: dog PDM RX config, slot 0, gain/clipping, partial frames, deadline, cleanup')


def test_speaker():
    # Reuse the complete production TTS harness; adapt only the simulated board expectations.
    run = runpy.run_path(str(ROOT/'tests/test-tts.py'))['main']
    harness = run.__globals__['HARNESS']
    for old, new in [('cfg->id==0','cfg->id==1'), ('bclk==42','bclk==41'), ('ws==40','ws==1'),
                     ('dout==39','dout==38'), ('if(duplex)*duplex=use_duplex;', 'assert(!duplex);')]:
        assert old in harness
        harness = harness.replace(old, new)
    # CAM-only duplex tests are inapplicable: dog must never request that hardware.
    start = harness.index('use_duplex=true;invoke_fused')
    end = harness.index('use_duplex=cut_duplex=false;', start)
    run.__globals__['HARNESS'] = harness[:start] + harness[end:]
    cc = os.environ.get('CC','cc')
    os.environ['CC'] = cc + ' -DWOODEN_DOG_CONNECTED=1 -DI2S_NUM_1=1 -DGPIO_NUM_41=41 -DGPIO_NUM_1=1 -DGPIO_NUM_38=38'
    try:
        run()
    finally:
        os.environ['CC'] = cc
    print('PASS: dog simplex I2S1 TX, GPIO41/1/38, no CAM duplex')


if __name__ == '__main__':
    test_mic()
    test_speaker()
