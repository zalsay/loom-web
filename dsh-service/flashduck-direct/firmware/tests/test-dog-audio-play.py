#!/usr/bin/env python3
"""Host-check the wooden-dog local wake prompt I2S1 speaker path."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
AUDIO = ROOT / 'wooden-dog' / 'audio'
PDM = r'''
#pragma once
#include <stddef.h>
typedef int esp_err_t;
typedef void *i2s_chan_handle_t;
typedef struct { int id, role, dma_desc_num, dma_frame_num, auto_clear_after_cb; } i2s_chan_config_t;
typedef struct { struct { int rate; } clk_cfg; struct { int bits, slots, slot_mask; } slot_cfg;
                 struct { int mclk, bclk, ws, dout, din; } gpio_cfg; } i2s_std_config_t;
typedef struct { int dummy; } i2s_chan_handle;
enum { ESP_OK=0, ESP_FAIL=-1, ESP_ERR_INVALID_SIZE=-2, I2S_NUM_1=1, I2S_ROLE_MASTER=1,
       I2S_DATA_BIT_WIDTH_16BIT=16, I2S_SLOT_MODE_STEREO=2, I2S_STD_SLOT_BOTH=3,
       I2S_GPIO_UNUSED=-1, GPIO_NUM_41=41, GPIO_NUM_1=1, GPIO_NUM_38=38 };
#define I2S_CHANNEL_DEFAULT_CONFIG(i,r) {.id=i,.role=r}
#define I2S_STD_CLK_DEFAULT_CONFIG(n) {.rate=n}
#define I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(b,m) {.bits=b,.slots=m}
#define ESP_LOGI(tag,...) ((void)(tag))
const char *esp_err_to_name(esp_err_t e){(void)e;return "error";}
'''
CHECK = r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "driver/i2s_std.h"
static int stage, writes, fail;
static size_t total;
static int16_t output[40000];
static i2s_chan_handle_t handle = (void *)0x1234;
int i2s_new_channel(const i2s_chan_config_t *c, i2s_chan_handle_t *tx, void *rx) {
    assert(c && c->id==I2S_NUM_1 && c->role==I2S_ROLE_MASTER && tx && !rx);
    assert(c->dma_desc_num==4 && c->dma_frame_num==256 && c->auto_clear_after_cb);
    if (fail==1) return ESP_FAIL;
    total=0; stage=1; *tx=handle; return ESP_OK;
}
int i2s_channel_init_std_mode(i2s_chan_handle_t h, const i2s_std_config_t *c) {
    assert(h==handle && c->clk_cfg.rate==16000 && c->slot_cfg.bits==16 && c->slot_cfg.slots==2 &&
           c->slot_cfg.slot_mask==I2S_STD_SLOT_BOTH && c->gpio_cfg.bclk==41 && c->gpio_cfg.ws==1 &&
           c->gpio_cfg.dout==38 && c->gpio_cfg.din==I2S_GPIO_UNUSED && c->gpio_cfg.mclk==I2S_GPIO_UNUSED);
    if (fail==2) return ESP_FAIL;
    stage=2; return ESP_OK;
}
int i2s_channel_enable(i2s_chan_handle_t h) { assert(h==handle && stage==2); if(fail==3)return ESP_FAIL; stage=3; return ESP_OK; }
int i2s_channel_disable(i2s_chan_handle_t h) { assert(h==handle && stage==3); if(fail==4)return ESP_FAIL; stage=2; return ESP_OK; }
int i2s_del_channel(i2s_chan_handle_t h) { assert(h==handle && (stage==1 || stage==2 || stage==3)); if(fail==5)return ESP_FAIL; stage=0; return ESP_OK; }
int i2s_channel_write(i2s_chan_handle_t h, const void *buf, size_t n, size_t *sent, uint32_t wait) {
    assert(h==handle && stage==3 && buf && n && n%sizeof(int32_t)==0 && wait>0 && wait<=1000);
    ++writes;
    if(fail==6)return ESP_FAIL;
    if(fail==7){*sent=n-4;return ESP_OK;}
    assert(total+n/4<=20000); memcpy(&output[2*total],buf,n); total+=n/4;
    *sent=n; return ESP_OK;
}
#include "dog_audio.c"
int main(void) {
    assert(dog_audio_prompt_samples()>0);
    assert(dog_audio_play_wake()==ESP_OK && stage==0 && writes>0);
    size_t samples=dog_audio_prompt_samples();
    const size_t lead=8*256;
    assert(samples==10880 && total==lead+samples+6*256);
    for(size_t i=0;i<2*lead;i++) assert(output[i]==0);
    int peak=0;
    for(size_t i=0;i<samples;i++) {
        int16_t sample=output[2*(lead+i)];
        assert(sample==wake_prompt[i]/4 && output[2*(lead+i)+1]==sample);
        if(sample>peak) peak=sample;
    }
    assert(peak>1000);
    for(size_t i=2*(lead+samples);i<2*total;i++) assert(output[i]==0);
    fail=6; assert(dog_audio_play_wake()==ESP_FAIL && stage==0);
    fail=7; assert(dog_audio_play_wake()==ESP_ERR_INVALID_SIZE && stage==0);
    for (fail=1; fail<=3; ++fail) { stage=0; assert(dog_audio_play_wake()!=ESP_OK && stage==0); }
    fail=4; stage=0; assert(dog_audio_play_wake()!=ESP_OK && stage==0);
    fail=5; stage=0; assert(dog_audio_play_wake()!=ESP_OK && stage==2);
    return 0;
}
'''

def main():
    with tempfile.TemporaryDirectory() as tmp:
        d=Path(tmp); (d/'driver').mkdir()
        (d/'esp_err.h').write_text('typedef int esp_err_t;\n')
        (d/'esp_log.h').write_text('#define ESP_LOGW(...) ((void)0)\n')
        (d/'driver/i2s_std.h').write_text(PDM)
        (d/'check.c').write_text(CHECK)
        cc=shlex.split(os.environ.get('CC','cc'))
        subprocess.run([*cc,'-std=c11','-Wall','-Wextra','-Werror','-I',str(d),'-I',str(AUDIO),str(d/'check.c'),'-o',str(d/'check')],check=True)
        subprocess.run([str(d/'check')],check=True,timeout=5)
        source=(ROOT/'wooden-dog/wake/dog_wake.c').read_text()
        parser=source[source.index('static bool usb_cue_requested'):source.index('static esp_err_t mic_stop')]
        (d/'usb.c').write_text(r'''
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
static const char *chunk;
static int usb_serial_jtag_read_bytes(void *buf, size_t n, unsigned wait) {
    size_t len=strlen(chunk);assert(!wait && len<=n);memcpy(buf,chunk,len);return (int)len;
}
'''+parser+r'''
int main(void){
    chunk=""; assert(!usb_cue_requested());
    chunk="c"; assert(!usb_cue_requested());
    chunk="ue\r\n"; assert(usb_cue_requested());
    chunk="cue\n"; assert(usb_cue_requested());
    chunk="wo zai\r"; assert(usb_cue_requested());
    chunk="blahcue\ncuex\n"; assert(!usb_cue_requested());
    chunk="cue\r"; assert(usb_cue_requested());
}
''')
        subprocess.run([*cc,'-std=c11','-Wall','-Wextra','-Werror',str(d/'usb.c'),'-o',str(d/'usb')],check=True)
        subprocess.run([str(d/'usb')],check=True,timeout=5)
    print('PASS: USB cue (LF, CR, CRLF, partial and invalid lines), PCM alignment and DMA drain')
    print('PASS: dog wake cue I2S1 TX, 16kHz mirrored stereo16, GPIO41/1/38, cleanup and failures')
if __name__=='__main__': main()
