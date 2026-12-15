#!/usr/bin/env python3
"""No network/USB/billable call. Run the real TTS worker, parser, PCM path and strict
JSON validator with only HTTP, clock, FreeRTOS and I2S replaced by deterministic fixtures."""
import argparse
import base64
import json
import os
from pathlib import Path
import runpy
import shlex
import struct
import subprocess
import sys
import tempfile

MAIN = Path(__file__).resolve().parents[1] / 'project' / 'main'
PORT = MAIN.parent / 'components' / 'duck_agent_port'

HARNESS = r'''
static unsigned refills_logged, start_logged, wait_logged;
#include "direct_tts.c"
#include <assert.h>
#include <limits.h>
#include <pthread.h>
#include <time.h>
#define AUDIO(x) "data: {\"choices\":[{\"delta\":{\"audio\":{\"data\":\"" x "\"}}}]}\n\n"
#define END "data: [DONE]\n\n"
static const char *good = ":heartbeat\r\n\r\nevent: message\r\ndata: {\"choices\":\r\ndata: [{\"delta\":{\"audio\":{\"data\":\"@LOW@\"}}}]}\r\n\r\n" AUDIO("@REST@") END;
static const char *wire,*mime;
static esp_http_client_config_t conf;
static int rx,tx,enabled,paused,resumed,requests,opened,headers,cleaned,written,expected,used,code;
static bool overlap,mode_ai=true,truncated,duplicate_mime,fail_i2s_init,fail_i2s_write,expect_fused;
static char body[400];static int32_t output[96000];static size_t count;
static void (*run_worker)(void *);
static void *worker_arg;
static _Atomic int64_t now;
static pthread_t thread;
static bool fail_task;
static atomic_bool gate, blocked;
static void *stream_thread(void *unused){stream_tx(unused);return NULL;}
void vTaskDelay(unsigned ticks){assert(ticks==1);nanosleep(&(struct timespec){.tv_nsec=100000},NULL);}
static void join_tx(void){assert(!pthread_join(thread,NULL));}
int64_t esp_timer_get_time(void){return now++;}
bool direct_app_ai_active(void){return mode_ai;}
bool duck_port_text_valid(const char *s,size_t max,bool m){(void)m;return s && *s && strnlen(s,max+1)<=max;}
static bool use_duplex, cut_duplex;
static unsigned duplex_writes, duplex_drains;
esp_err_t direct_voice_pause_for_playback(bool fused,bool *duplex){
    assert(fused==expect_fused && (fused || !duplex));
    if(duplex)*duplex=use_duplex;
    if(overlap)return ESP_ERR_INVALID_STATE;
    assert(rx&&!tx);rx=0;paused++;return ESP_OK;
}
esp_err_t direct_barge_audio_write(const int16_t *pcm,size_t n,int32_t gain){
    assert(use_duplex && expect_fused && !tx && !rx && pcm && n && gain==19824);
    duplex_writes++;return cut_duplex?ESP_ERR_INVALID_STATE:ESP_OK;
}
unsigned direct_barge_audio_dma_us(void){assert(use_duplex);return 64000u;}
esp_err_t direct_barge_audio_drain(void){
    assert(use_duplex && !tx && !cut_duplex && direct_tts_playing_pcm());duplex_drains++;return ESP_OK;
}
void direct_voice_resume_after_playback(void){assert(!rx&&!tx&&!enabled);rx=1;resumed++;}
int xTaskCreate(void (*cb)(void*),const char *name,int stack,void *data,int prio,void *out){
    assert(!run_worker);
    if(cb==stream_tx){
        assert(!strcmp(name,"duck_sse_tx") && stack==4096 && !data && prio==4 && !out);
        return !fail_task && !pthread_create(&thread,NULL,stream_thread,NULL);
    }
    run_worker=cb;worker_arg=data;return 1;
}
void vTaskDelete(void *task){(void)task;}
int i2s_new_channel(const i2s_chan_config_t *cfg,void **out,void **mic){assert(!rx&&!mic&&cfg->id==0&&cfg->role==1&&cfg->dma_desc_num==6&&cfg->dma_frame_num==120&&cfg->auto_clear_after_cb);*out=&tx;tx=1;return ESP_OK;}
int i2s_channel_init_std_mode(void *handle,const i2s_std_config_t *std){assert(handle==&tx && tx==1);assert(std->clk_cfg.rate==16000 && std->slot_cfg.bits==32 && std->slot_cfg.mode==I2S_SLOT_MODE_MONO && std->slot_cfg.slot_mask==I2S_STD_SLOT_LEFT);assert(std->gpio_cfg.bclk==42 && std->gpio_cfg.ws==40 && std->gpio_cfg.dout==39 && std->gpio_cfg.din==-1&&std->gpio_cfg.mclk==-1);return fail_i2s_init?ESP_FAIL:ESP_OK;}
int i2s_channel_enable(void *h){assert(h==&tx&&!rx&&tx==1&&!enabled);enabled=1;return ESP_OK;}
static unsigned tx_writes, stop_on_write;
int i2s_channel_write(void *h,const void *src,size_t size,size_t *sent,int wait){
    assert(h==&tx&&!rx&&tx&&enabled&&size%4==0&&size<=480&&wait>0&&wait<1000);
    if(gate){blocked=true;while(gate)vTaskDelay(1);}
    if(++tx_writes==stop_on_write){
        assert(direct_tts_playing_pcm());
        assert(direct_tts_interrupt_reply_pcm());
        assert(direct_tts_interrupt_reply_pcm()); /* A second key while unwinding is still consumed. */
    }
    if(fail_i2s_write)return ESP_FAIL;
    assert(count+size/4<=sizeof(output)/sizeof(*output));
    memcpy(output+count,src,size);count+=size/4;*sent=size;return ESP_OK;
}
int i2s_channel_disable(void *h){assert(h==&tx && enabled);enabled=0;return ESP_OK;}
int i2s_del_channel(void *h){assert(h==&tx && tx && !enabled);tx=0;return ESP_OK;}
int esp_crt_bundle_attach(void *x){(void)x;return 0;}
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *cfg){assert(!strcmp(cfg->url,"https://pie.meetlife.com.cn/pi-api/api/tts/mimo") && cfg->method==HTTP_METHOD_POST && cfg->transport_type==HTTP_TRANSPORT_OVER_SSL && cfg->disable_auto_redirect && cfg->max_authorization_retries==-1 && cfg->crt_bundle_attach==esp_crt_bundle_attach);assert(tx && !rx);requests++;conf=*cfg;used=written=headers=0;return &tx;}
static char mock_token[3073];
int esp_http_client_set_header(void *h,const char *k,const char *v){(void)h;if(!strcmp(k,"Authorization")){assert(!strncmp(v,"Bearer ",7)&&!strcmp(v+7,mock_token)&&conf.buffer_size_tx>(int)strlen(v)+40);headers|=1;}else if(!strcmp(k,"Accept")){assert(!strcmp(v,"text/event-stream"));headers|=2;}else if(!strcmp(k,"Content-Type")){assert(!strcmp(v,"application/json"));headers|=4;}else assert(0);return ESP_OK;}
int esp_http_client_open(void*h,int len){(void)h;assert(headers==7&&len<400);expected=len;opened++;return ESP_OK;}
int esp_http_client_write(void*h,const char *s,int n){(void)h;int len=n>7?7:n;assert(written+len<=expected);memcpy(body+written,s,len);written+=len;body[written]=0;return len;}
int64_t esp_http_client_fetch_headers(void*h){(void)h;assert(written==expected);cJSON*j=duck_port_parse_json(body);assert(j&&j->child&&!j->child->next&&!strcmp(j->child->string,"text")&&!strcmp(j->child->valuestring,"朗读这句。"));cJSON_Delete(j);if(mime){esp_http_client_event_t e={.event_id=HTTP_EVENT_ON_HEADER,.header_key="Content-Type",.header_value=(char*)mime,.user_data=conf.user_data};conf.event_handler(&e);if(duplicate_mime)conf.event_handler(&e);}return 0;}
int esp_http_client_get_status_code(void*h){(void)h;return code;}
int esp_http_client_read(void*h,char *out,int max){(void)h;assert(max>0);if(wire[used]){*out=wire[used++];return 1;}return 0;}
bool esp_http_client_is_complete_data_received(void*h){(void)h;return !truncated;}
int esp_http_client_cleanup(void*h){(void)h;cleaned++;return ESP_OK;}
static void invoke(const char *reply,bool success,int expected_http){
    wire=reply;count=0;int before=requests;char source[48]="朗读这句。";esp_err_t value;int http;
    assert(!direct_tts_busy() && !direct_tts_poll(&value,&http));
    assert(direct_tts_begin(mock_token,source)==ESP_OK);memset(source,'?',strlen(source));
    assert(direct_tts_busy() && direct_tts_begin(mock_token,"double")==ESP_ERR_INVALID_STATE && requests==before);
    assert(!worker_arg);run_worker(worker_arg);run_worker=NULL;
    assert(!direct_tts_busy()&&direct_tts_begin(mock_token,"unconsumed")==ESP_ERR_INVALID_STATE);
    assert(direct_tts_poll(&value,&http)&&!direct_tts_poll(&value,&http));
    if((value==ESP_OK)!=success || http!=expected_http){fprintf(stderr,"unexpected result %d http %d for %.55s\n",value,http,reply);abort();}
    assert(requests==before+(expected_http?1:0) && cleaned==requests && opened==requests && !tx&&!enabled&&rx && paused==resumed);
}
static bool voice_active(int64_t deadline){return esp_timer_get_time()<deadline;}
static esp_err_t voice_block(void *ctx,const int16_t *pcm,size_t n){return direct_tts_voice_write(ctx,pcm,n);}
static void invoke_fused(const char *pcm,bool success,bool complete){
    int before=requests;count=0;expect_fused=true;
    int64_t deadline=now+100000;
    direct_tts_voice_player_t *player=direct_tts_voice_begin(deadline,voice_active);
    if(player){
        assert(direct_tts_busy() && !direct_tts_playing_pcm() && !run_worker && !rx && (tx!=0)==!use_duplex);
        assert(direct_tts_voice_dma_us(player)==(use_duplex?64000u:45000u));
        assert(!direct_tts_voice_begin(deadline,voice_active));
        assert(direct_tts_begin(mock_token,"double")==ESP_ERR_INVALID_STATE);
        duck_tts_stream_t stream;
        duck_tts_stream_init(&stream,NULL,voice_block,player);
        bool ok=duck_tts_pcm_feed64(&stream,pcm,3072,DUCK_TTS_PCM_CAP,true)==ESP_OK;
        if(ok){assert(!rx && (use_duplex?duplex_writes>0:(count>0 && enabled)));if(complete)ok=duck_tts_pcm_finish(&stream)==ESP_OK;}
        assert((direct_tts_voice_finish(player,ok && complete)==ESP_OK)==success);
    }else assert(!success);
    esp_err_t e;int http;
    assert(!direct_tts_busy() && !direct_tts_playing_pcm() && !direct_tts_poll(&e,&http) && !run_worker);
    assert(requests==before && !tx && !enabled && rx && paused==resumed);
    expect_fused=false;
}
static void check_buffered_reply(void){
    /* Every third source frame changes, including sign. Replaying any suffix
     * instead of the original beginning cannot match this expected sequence. */
    enum { GROUPS=390, FRAMES=2*GROUPS };
    uint8_t source[6*GROUPS], saved[sizeof(source)];
    int32_t expected_output[FRAMES];
    for(int i=0;i<GROUPS;i++){
        const int16_t a=(int16_t)(300+9*i), b=(int16_t)(-600+3*i), c=(int16_t)(900-6*i);
        const uint16_t samples[]={ (uint16_t)a, (uint16_t)b, (uint16_t)c };
        for(unsigned j=0;j<3;j++){
            source[6*i+2*j]=(uint8_t)samples[j];
            source[6*i+2*j+1]=(uint8_t)(samples[j]>>8);
        }
        expected_output[2*i]=(2*a+b)/3*19824;
        expected_output[2*i+1]=(b+2*c)/3*19824;
    }
    memcpy(saved,source,sizeof(source));
    const duck_voice_clip_t clip={.data=source,.bytes=sizeof(source)};
    const duck_voice_clip_t invalid={.data=source,.bytes=sizeof(source)-1};
    esp_err_t e;bool stopped;
    const unsigned writes_before=duplex_writes, drains_before=duplex_drains;
    expect_fused=true;
    for(unsigned i=0;i<3;i++){
        count=0;tx_writes=0;stop_on_write=i==1?2:0;
        assert(direct_tts_stream_push(source,1000,now+100000,voice_active)==ESP_OK);
        assert(!count && !rx && !enabled && !run_worker); /* below pre-roll */
        assert(direct_tts_stream_push(source+1000,sizeof(source)-1000,now+100000,voice_active)==ESP_OK);
        assert((direct_tts_stream_end(i!=2,&stopped)==ESP_OK)==(i!=2));
        join_tx();assert(stopped==(i==1) && rx && !enabled && !tx && paused==resumed);
        if(i==0)assert(count==FRAMES+(TX_DMA_COUNT+2)*TX_DMA_FRAMES && !memcmp(output,expected_output,sizeof(expected_output)));
        if(i==1)assert(tx_writes==2);
        if(i==2)assert(count<=FRAMES);
    }
    count=0;tx_writes=0;stop_on_write=0;
    assert(direct_tts_stream_push(source,6,now+100000,voice_active)==ESP_OK && !count);
    assert(direct_tts_stream_end(true,&stopped)==ESP_OK && !stopped);join_tx();
    assert(count==2+(TX_DMA_COUNT+2)*TX_DMA_FRAMES && !memcmp(output,expected_output,2*sizeof(*output)));
    count=0;
    assert(direct_tts_stream_push(source,6,now+100000,voice_active)==ESP_OK);
    assert(direct_tts_interrupt_reply_pcm());
    assert(direct_tts_stream_push(source,6,now+100000,voice_active)==ESP_OK);
    assert(direct_tts_stream_end(true,&stopped)==ESP_OK && stopped && !count);join_tx();
    fail_task=true;
    assert(direct_tts_stream_push(source,6,now+100000,voice_active)==ESP_ERR_NO_MEM);
    assert(direct_tts_stream_end(false,&stopped)!=ESP_OK && rx && !tx && paused==resumed);
    fail_task=false;
    /* A clocked sink can be blocked while the TLS task fills the ring. Cross
     * the wrap point with non-periodic input and compare every output frame. */
    const int64_t deadline=now+10000000;
    gate=true;blocked=false;
    for(int i=0;i<7;i++)assert(direct_tts_stream_push(source,sizeof(source),deadline,voice_active)==ESP_OK);
    while(!blocked)vTaskDelay(1);
    for(int i=7;i<35;i++)assert(direct_tts_stream_push(source,sizeof(source),deadline,voice_active)==ESP_OK);
    assert(!atomic_load(&live.read) && atomic_load(&live.written)==35*sizeof(source));
    gate=false;
    for(int i=35;i<85;i++)assert(direct_tts_stream_push(source,sizeof(source),deadline,voice_active)==ESP_OK);
    assert(direct_tts_stream_end(true,&stopped)==ESP_OK && !stopped);join_tx();
    assert(count==85*FRAMES+(TX_DMA_COUNT+2)*TX_DMA_FRAMES);
    for(int i=0;i<85;i++)assert(!memcmp(output+i*FRAMES,expected_output,sizeof(expected_output)));
    /* Force a gap longer than the DMA budget. Wait for re-priming instead
     * of stuttering through a single tiny packet; EOF flushes the tail. */
    count=0;
    for(int i=0;i<7;i++)assert(direct_tts_stream_push(source,sizeof(source),deadline,voice_active)==ESP_OK);
    while(atomic_load(&live.read)!=7*sizeof(source))vTaskDelay(1);
    for(int i=0;i<20;i++){now+=10000;vTaskDelay(1);}
    assert(direct_tts_stream_push(source,6,deadline,voice_active)==ESP_OK);
    assert(direct_tts_stream_end(true,&stopped)==ESP_OK && !stopped);join_tx();
    assert(count==7*FRAMES+2+(TX_DMA_COUNT+2)*TX_DMA_FRAMES && refills_logged==1 && wait_logged>=45);
    assert(start_logged<100);
    /* Exhaust the software queue only after the last audio packet: a late
     * HTTP terminator is not an audible mid-sentence refill. */
    count=0;
    for(int i=0;i<7;i++)assert(direct_tts_stream_push(source,sizeof(source),deadline,voice_active)==ESP_OK);
    while(atomic_load(&live.read)!=7*sizeof(source))vTaskDelay(1);
    for(int i=0;i<20;i++){now+=10000;vTaskDelay(1);}
    assert(direct_tts_stream_end(true,&stopped)==ESP_OK && !stopped);join_tx();
    assert(count==7*FRAMES+(TX_DMA_COUNT+2)*TX_DMA_FRAMES && !refills_logged);
    count=0;
    assert(direct_tts_stream_push(source,6,now+10000,voice_active)==ESP_OK);
    now+=20000;
    assert(direct_tts_stream_end(true,&stopped)!=ESP_OK && !stopped && !count && rx && !tx);join_tx();
    fail_i2s_write=true;
    assert(direct_tts_stream_push(source,6,deadline,voice_active)==ESP_OK);
    assert(direct_tts_stream_end(true,&stopped)!=ESP_OK && !stopped && rx && !tx);join_tx();
    fail_i2s_write=false;
    fail_i2s_init=true;
    assert(direct_tts_stream_push(source,sizeof(source),now+100000,voice_active)!=ESP_OK);
    assert(direct_tts_stream_end(false,&stopped)!=ESP_OK && !tx && rx && paused==resumed);
    fail_i2s_init=false;expect_fused=false;
    const int before=requests, original_paused=paused;
    assert(direct_tts_begin_reply_pcm(&invalid)==ESP_ERR_INVALID_ARG);
    assert(!direct_tts_interrupt_reply_pcm());
    mode_ai=false;assert(direct_tts_begin_reply_pcm(&clip)==ESP_ERR_INVALID_STATE);mode_ai=true;
    for(unsigned attempt=0;attempt<2;attempt++){
        count=0;tx_writes=0;stop_on_write=attempt?0:2;
        assert(direct_tts_begin_reply_pcm(&clip)==ESP_OK && run_worker && worker_arg==&clip);
        assert(rx && !tx && !direct_tts_playing_pcm());
        assert(direct_tts_begin_reply_pcm(&clip)==ESP_ERR_INVALID_STATE);
        assert(direct_tts_begin_prompt()==ESP_ERR_INVALID_STATE);
        assert(!direct_tts_poll_reply_pcm(&e,&stopped));
        run_worker(worker_arg);run_worker=NULL;worker_arg=NULL;
        assert(direct_tts_poll_reply_pcm(&e,&stopped) && !direct_tts_poll_reply_pcm(&e,&stopped));
        assert(rx && !tx && !enabled && paused==resumed && paused==original_paused+1+(int)attempt);
        assert(!direct_tts_playing_pcm() && !direct_tts_busy() && !direct_tts_interrupt_reply_pcm());
        assert(duplex_writes==writes_before && duplex_drains==drains_before && requests==before);
        assert(!memcmp(source,saved,sizeof(source)));
        if(!attempt){
            /* No later writes or zero-filled drain after the in-flight write. */
            assert(stopped && e==ESP_OK && tx_writes==2);
            assert(count>0 && count<FRAMES);
            assert(!memcmp(expected_output,output,count*sizeof(*output)));
        }else{
            assert(!stopped && e==ESP_OK && count==FRAMES+(TX_DMA_COUNT+2)*TX_DMA_FRAMES);
            assert(!memcmp(expected_output,output,sizeof(expected_output)));
            for(size_t i=FRAMES;i<count;i++)assert(output[i]==0);
        }
    }
}
static void check_prompt(int32_t gain){
    esp_err_t e;int before=requests;count=0;
    assert(direct_tts_begin_prompt()==ESP_OK && !worker_arg && run_worker);
    run_worker(worker_arg);run_worker=NULL;
    assert(direct_tts_poll_prompt(&e) && e==ESP_OK && requests==before && rx && !tx);
    const size_t n=sizeof(prompt_wo_zai)/sizeof(*prompt_wo_zai);
    assert(count==n+(TX_DMA_COUNT+2)*TX_DMA_FRAMES);
    for(size_t i=0;i<n;i++)assert(output[i]==(int32_t)prompt_wo_zai[i]*gain);
}
static void check_pairing_prompt(void){
    esp_err_t e;int before=requests;count=0;
    mode_ai=false;assert(direct_tts_begin_pairing_prompt()==ESP_ERR_INVALID_STATE);mode_ai=true;
    assert(direct_tts_begin_pairing_prompt()==ESP_OK && run_worker);
    assert(direct_tts_begin_prompt()==ESP_ERR_INVALID_STATE);
    run_worker(worker_arg);run_worker=NULL;worker_arg=NULL;
    assert(direct_tts_poll_prompt(&e) && e==ESP_OK && requests==before && rx && !tx && paused==resumed);
    const size_t n=sizeof(prompt_pairing)/sizeof(*prompt_pairing);
    assert(n>=8000 && n<=32000 && count==n+(TX_DMA_COUNT+2)*TX_DMA_FRAMES);
    for(size_t i=0;i<n;i++)assert(output[i]==(int32_t)prompt_pairing[i]*19824);
    for(size_t i=n;i<count;i++)assert(output[i]==0);
}
static void check_volume_prompt(unsigned percentage,bool success){
    const unsigned index=(percentage-5)/10;
    const uint8_t *data=_binary_direct_volume_prompts_pcm_start;
    esp_err_t e;int status,before=requests;count=0;
    assert(direct_tts_begin_volume_prompt(percentage)==ESP_OK && run_worker);
    assert(direct_tts_begin_prompt()==ESP_ERR_INVALID_STATE && !direct_tts_poll_prompt(&e));
    run_worker(worker_arg);run_worker=NULL;worker_arg=NULL;
    assert(!direct_tts_poll(&e,&status));
    assert(direct_tts_poll_prompt(&e) && (e==ESP_OK)==success && !direct_tts_poll_prompt(&e));
    assert(requests==before && rx && !tx && !enabled && paused==resumed);
    if(!success){assert(count==0);return;}
    const size_t n=data[2*index]+256u*data[2*index+1];
    size_t offset=20;
    for(unsigned i=0;i<index;i++)offset+=2*(data[2*i]+256u*data[2*i+1]);
    assert(count==n+(TX_DMA_COUNT+2)*TX_DMA_FRAMES);
    const int32_t gains[]={4096,4096,4096,8028,13271,19824,27688,36864,47349,59146};
    bool negative=false,positive=false;
    for(size_t i=0;i<n;i++){
        int16_t sample;
        memcpy(&sample,data+offset+2*i,2);
        negative|=sample<0;positive|=sample>0;
        assert(output[i]==sample*gains[index]);
    }
    assert(negative && positive);
    for(size_t i=n;i<count;i++)assert(output[i]==0);
}
int main(void){
    rx=1;memset(mock_token,'T',sizeof(mock_token)-1);code=200;mime="text/event-stream; charset=UTF-8";
    mode_ai=false;assert(direct_tts_begin(mock_token,"fixture")==ESP_ERR_INVALID_STATE);mode_ai=true;
    assert(direct_tts_begin("bad\nheader","fixture")==ESP_ERR_INVALID_ARG && direct_tts_begin(mock_token," \t  ")==ESP_ERR_INVALID_ARG);
    overlap=true;invoke(good,false,0);overlap=false;fail_i2s_init=true;invoke(good,false,0);fail_i2s_init=false;
    check_prompt(19824); /* Wake greeting uses the same 55% boot default. */
    check_pairing_prompt();
    invoke(good,true,200);assert(count==2+(TX_DMA_COUNT+2)*TX_DMA_FRAMES);assert(output[0]==1333*19824 && output[1]==2666*19824);for(size_t i=2;i<count;i++)assert(output[i]==0);
    invoke(AUDIO("@ALL@") "data: {\"choices\":[{\"finish_reason\":\"stop\"}]}",true,200);
    invoke(":ping\n\n" END,false,200);invoke(AUDIO("AA==") END,false,200);
    invoke(AUDIO("@ALL@"),false,200);truncated=true;invoke(AUDIO("@ALL@") "data: [DONE]",false,200);truncated=false;
    invoke(AUDIO("@ALL@") "event: error\ndata: [DONE]\n\n",false,200);
    invoke(AUDIO("@ALL@") "data: {\"error\":\"failed\",\"choices\":[{\"finish_reason\":\"stop\"}]}\n\n",false,200);
    invoke("data: {\"choices\":null,\"choices\":[{}]}\n\n" END,false,200);
    invoke("data: {bad JSON}\n\n",false,200);invoke(AUDIO("A===") END,false,200);
    invoke(AUDIO("ABC=") END,false,200); invoke(AUDIO("A!AA") END,false,200);
    invoke(AUDIO("AA\\u0000AAA") END,false,200);
    invoke(AUDIO("@ALL@") "data: {\"choices\":[{\"finish_reason\":\"length\"}]}\n\n",false,200);
    duplicate_mime=true;invoke(good,false,200);duplicate_mime=false;
    const char *types[]={NULL,"application/json","text/event-streaming","text/event-stream; charset=latin1"};
    for(size_t i=0;i<4;i++){mime=types[i];invoke(good,false,200);}mime="text/event-stream";
    int statuses[]={301,400,401,403,429,502};for(size_t i=0;i<6;i++){code=statuses[i];invoke(good,false,code);}code=200;
    char *big=malloc(DUCK_TTS_EVENT_CAP+8);memset(big,'x',DUCK_TTS_EVENT_CAP+7);big[DUCK_TTS_EVENT_CAP+7]=0;invoke(big,false,200);free(big);
    fail_i2s_write=true;invoke(good,false,200);fail_i2s_write=false;
    invoke_fused("@ALL@",true,true);
    assert(count==2+(TX_DMA_COUNT+2)*TX_DMA_FRAMES && output[0]==1333*19824 && output[1]==2666*19824);
    invoke_fused("@ALL@",false,false);assert(count==2); /* Abort after first audio: no drain. */
    use_duplex=true;invoke_fused("@ALL@",true,true);assert(duplex_drains==1);
    cut_duplex=true;invoke_fused("@ALL@",false,true);assert(duplex_drains==1);
    use_duplex=cut_duplex=false;
    fail_i2s_write=true;invoke_fused("@ALL@",false,true);fail_i2s_write=false;
    fail_i2s_init=true;invoke_fused("@ALL@",false,true);fail_i2s_init=false;
    overlap=true;invoke_fused("@ALL@",false,true);overlap=false;
    check_buffered_reply();
    assert(direct_tts_adjust_volume(true)==65);
    check_prompt(27688);
    invoke_fused("@ALL@",true,true);assert(output[0]==1333*27688);
    invoke(good,true,200);assert(output[0]==1333*27688);
    assert(direct_tts_adjust_volume(false)==55);
    for(unsigned level=65;level<=95;level+=10)assert(direct_tts_adjust_volume(true)==level);
    assert(direct_tts_adjust_volume(true)==95);
    check_prompt(59146);
    check_volume_prompt(95,true); /* report the actual clip even at the ceiling */
    invoke_fused("@MAX@",true,true);
    assert(output[0]==INT16_MIN*59146 && output[2]==INT16_MAX*59146 && output[3]==INT16_MAX*59146);
    for(unsigned level=85;;level-=10){
        assert(direct_tts_adjust_volume(false)==level);check_volume_prompt(level,true);
        if(level==5)break;
    }
    assert(direct_tts_adjust_volume(false)==5);check_volume_prompt(5,true);
    mode_ai=false;assert(direct_tts_begin_volume_prompt(5)==ESP_ERR_INVALID_STATE);mode_ai=true;
    assert(direct_tts_begin_volume_prompt(0)==ESP_ERR_INVALID_ARG &&
           direct_tts_begin_volume_prompt(10)==ESP_ERR_INVALID_ARG &&
           direct_tts_begin_volume_prompt(105)==ESP_ERR_INVALID_ARG);
    fail_i2s_write=true;check_volume_prompt(5,false);fail_i2s_write=false;
    check_volume_prompt(5,true);check_prompt(163);
    puts("PASS: ten offline volume clips, 55% default, 95% ceiling and saturation; legacy TTS/SSE, fused and local prompts; buffered simplex PCM stops mid-write without drain, restores RX, and replays original samples from start without HTTP (HTTP/I2S/tasks simulated)");
}
'''


def main():
    ap=argparse.ArgumentParser(description=__doc__);ap.add_argument('--cjson',type=Path,default=MAIN.parent/'managed_components/espressif__cjson'); cj=ap.parse_args().cjson.resolve()
    if not (cj/'cJSON.c').is_file(): cj=cj/'cJSON'
    if not (cj/'cJSON.c').is_file(): ap.error('provide path to the managed ESP cJSON component')
    headers=runpy.run_path(str(PORT/'test-provider.py'))['HEADERS'].copy()
    headers['freertos/FreeRTOS.h']='#pragma once\n#define pdPASS 1\n'
    headers['freertos/task.h']='int xTaskCreate(void(*cb)(void*),const char*,int,void*,int,void*); void vTaskDelete(void*); void vTaskDelay(unsigned);'
    headers['esp_log.h']='#define ESP_LOGI(tag,fmt,pcm,start,refills,wait) do { start_logged=(start); refills_logged=(refills); wait_logged=(wait); } while(0)'
    headers['driver/i2s_std.h']='''#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
typedef void *i2s_chan_handle_t;
typedef struct {int id,role,dma_desc_num,dma_frame_num;bool auto_clear_after_cb;} i2s_chan_config_t;
typedef struct {struct {int rate;} clk_cfg;struct {int bits,mode,slot_mask;} slot_cfg;struct {int mclk,bclk,ws,dout,din;} gpio_cfg;} i2s_std_config_t;
#define I2S_CHANNEL_DEFAULT_CONFIG(i,r) {.id=i,.role=r}
#define I2S_STD_CLK_DEFAULT_CONFIG(hz) {.rate=hz}
#define I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(b,m) {.bits=b,.mode=m}
enum {I2S_NUM_0=0,I2S_ROLE_MASTER=1,I2S_GPIO_UNUSED=-1,GPIO_NUM_42=42,GPIO_NUM_40=40,GPIO_NUM_39=39,I2S_DATA_BIT_WIDTH_32BIT=32,I2S_SLOT_MODE_MONO=1,I2S_STD_SLOT_LEFT=1};
int i2s_new_channel(const i2s_chan_config_t*,void**,void**); int i2s_channel_init_std_mode(void*,const i2s_std_config_t*);int i2s_channel_enable(void*); int i2s_channel_write(void*,const void*,size_t,size_t*,int);int i2s_channel_disable(void*);int i2s_del_channel(void*);'''
    raw=struct.pack('<hhh',1000,2000,3000)
    extremes=struct.pack('<6h',-32768,-32768,32767,32767,32767,32767)
    body=HARNESS.replace('@LOW@',base64.b64encode(raw[:1]).decode()).replace('@REST@',base64.b64encode(raw[1:]).decode()).replace('@ALL@',base64.b64encode(raw).decode()).replace('@MAX@',base64.b64encode(extremes).decode())
    with tempfile.TemporaryDirectory(prefix='duck-tts-tests-') as tmp:
        d=Path(tmp)
        for name,data in headers.items():
            p=d/name;p.parent.mkdir(exist_ok=True,parents=True);p.write_text(data)
        (d/'test.c').write_text('#include "duck_json.h"\n'+body)
        # Link the same raw PCM as ESP-IDF, using host assembler directives.
        asset=MAIN/'direct_volume_prompts.pcm'
        pack=asset.read_bytes()
        lengths=struct.unpack_from('<10H',pack)
        assert all(16000 <= length <= 48000 for length in lengths) and len(pack)==20+2*sum(lengths)
        clips=set(); offset=20
        for length in lengths:
            clips.add(pack[offset:offset+2*length]); offset+=2*length
        assert len(clips)==10
        mac=sys.platform=='darwin'
        sym=('__' if mac else '_')+'binary_direct_volume_prompts_pcm_'
        asm='.section __TEXT,__const' if mac else '.section .rodata'
        asm+=f'\n.globl {sym}start\n.globl {sym}end\n{sym}start:'
        asm+=f'\n.incbin {json.dumps(str(asset),ensure_ascii=False)}\n{sym}end:\n'
        if not mac: asm+='.section .note.GNU-stack,"",%progbits\n'
        (d/'asset.S').write_text(asm)
        exe=d/'check'; flags=['-Wl,-dead_strip'] if mac else ['-Wl,--gc-sections']
        subprocess.run([*shlex.split(os.environ.get('CC','cc')),'-std=c11','-D_POSIX_C_SOURCE=200809L','-Wall','-Wextra','-Werror','-ffunction-sections','-fdata-sections',*flags,'-I',str(d),'-I',str(MAIN),'-I',str(PORT/'include'),'-I',str(PORT/'upstream/main'),'-I',str(cj),str(d/'test.c'),str(d/'asset.S'),str(PORT/'provider.c'),str(MAIN/'direct_tts_stream.c'),str(cj/'cJSON.c'),'-o',str(exe)],check=True)
        subprocess.run([str(exe)],check=True,timeout=15)

if __name__=='__main__': main()
