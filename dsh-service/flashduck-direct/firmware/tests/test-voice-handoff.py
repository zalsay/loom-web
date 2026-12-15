#!/usr/bin/env python3
"""Exercise the actual direct_voice handoff functions with simulated RX/RTOS threads. No radio or board."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile

FIRMWARE = Path(__file__).resolve().parents[1]
PRELUDE = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>
#include <pthread.h>
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include "direct_barge_capture.h"
typedef int esp_err_t;enum {ESP_OK,ESP_FAIL,ESP_ERR_INVALID_STATE,ESP_ERR_TIMEOUT,ESP_ERR_INVALID_ARG};
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGI(...) ((void)0)
static void *heap_caps_malloc(size_t n,int caps){assert(caps==3);return malloc(n);}
static void discard_wav(uint8_t **wav){free(*wav);*wav=NULL;}
typedef void model_iface_data_t;
typedef struct {void(*clean)(void*);} esp_mn_iface_t;
#define pdMS_TO_TICKS(n) (n)
static void delayms(unsigned ms){struct timespec t={.tv_sec=ms/1000,.tv_nsec=(ms%1000)*1000000};nanosleep(&t,NULL);}
static void vTaskDelay(unsigned t){(void)t;delayms(1);}
static int64_t esp_timer_get_time(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return ((int64_t)t.tv_sec*1000000+t.tv_nsec/1000)*4;}
static bool direct_app_ai_active(void){return true;}
static atomic_bool capture,voice_response,holding,up,rx,reject_stop,reject_start;
static atomic_bool duplex_open,duplex_reject,duplex_stuck,read_fault,muted,audible_now,speech_now,interrupted;
static atomic_int starts,stops,cleans,read_faults;
static bool direct_asr_interrupt_playback(void){assert(holding && voice_response);interrupted=true;return true;}
static void direct_asr_cancel(void){}
static esp_err_t direct_barge_audio_start(void){
    assert(!rx && !duplex_open);duplex_open=true;return duplex_reject?ESP_FAIL:ESP_OK;
}
static esp_err_t direct_barge_audio_stop(void){
    if(duplex_stuck)return ESP_FAIL;
    duplex_open=false;return ESP_OK;
}
static esp_err_t direct_barge_audio_read(const int16_t **out,size_t *n,bool *vad,bool *audible){
    static const int16_t pcm[320]={123};
    assert(duplex_open);delayms(1);if(read_fault){read_faults++;return ESP_FAIL;}
    *out=pcm;*n=320;*audible=audible_now && !muted;*vad=speech_now;return ESP_OK;
}
static esp_err_t direct_barge_audio_cut(void){assert(duplex_open);muted=true;return ESP_OK;}
static bool direct_asr_hold_for_playback(bool response){if(!up||(response?!voice_response:capture||voice_response))return false;bool prior=false;return atomic_compare_exchange_strong(&holding,&prior,true);}
static void direct_asr_release_playback(void){holding=false;}
static void direct_asr_source_ready(bool b){up=b;}
static void direct_asr_source_paused(void){assert(holding);up=false;}
static bool direct_mic_released(void){return !rx;}
static void direct_mic_stop(void){stops++;assert(rx);if(!reject_stop)rx=false;}
static esp_err_t direct_mic_start(void){starts++;assert(!rx);if(reject_start)return ESP_FAIL;rx=true;return ESP_OK;}
static void clean(void*x){(void)x;cleans++;}
'''
HARNESS = r'''
static atomic_bool worker_run;static bool mic_open;
static void*worker(void *unused){(void)unused;esp_mn_iface_t mn={.clean=clean};voice_barge_t barge={0};while(worker_run){
 esp_err_t e=playback==NORMAL?ESP_OK:service_playback(&mn,NULL,&mic_open,&barge);
 if(e!=ESP_OK){/* same teardown as the real worker, tested from its source below */
 WORKER_CLEANUP
 worker_run=false;break;}
 delayms(1);}return NULL;}
static void fresh(void){
 playback=NORMAL;up=true;rx=true;capture=false;voice_response=false;holding=false;reject_stop=false;reject_start=false;mic_open=true;worker_run=true;
 duplex_open=duplex_reject=duplex_stuck=read_fault=muted=audible_now=speech_now=interrupted=false;barge_slot=NULL;direct_voice_barge_online(true);
}
static void wait_resume(void){for(int i=0;i<200&&holding;i++)delayms(1);assert(!holding);}
static void end_worker(pthread_t thread){worker_run=false;pthread_join(thread,NULL);}
int main(void){pthread_t thread;bool duplex=false;uint8_t *wav=NULL;
 fresh();capture=true;assert(direct_voice_pause_for_playback(false,NULL)==ESP_ERR_INVALID_STATE&&rx&&!holding&&!stops);capture=false;
 assert(!pthread_create(&thread,NULL,worker,NULL));assert(direct_voice_pause_for_playback(false,NULL)==ESP_OK&&!rx&&!up&&holding&&stops==1&&!duplex_open);
 assert(direct_voice_pause_for_playback(false,NULL)==ESP_ERR_INVALID_STATE);direct_voice_resume_after_playback();
 /* Replay may acquire simplex before the mic task acknowledges the previous release. */
 assert(direct_voice_pause_for_playback(false,NULL)==ESP_OK&&!rx&&!up&&holding&&starts==1&&stops==2);
 direct_voice_resume_after_playback();wait_resume();assert(rx&&up&&starts==2&&cleans==4);end_worker(thread);
 fresh();voice_response=true;assert(direct_voice_pause_for_playback(false,NULL)==ESP_ERR_INVALID_STATE);
 assert(!pthread_create(&thread,NULL,worker,NULL));assert(direct_voice_pause_for_playback(true,NULL)==ESP_OK&&!rx&&!up&&holding&&!duplex_open);
 direct_voice_resume_after_playback();wait_resume();assert(rx&&up&&!duplex_open);end_worker(thread);
 fresh();voice_response=true;
 assert(!pthread_create(&thread,NULL,worker,NULL));assert(direct_voice_pause_for_playback(true,&duplex)==ESP_OK&&duplex&&!rx&&!up&&holding);
 speech_now=true;delayms(12);assert(!interrupted && !direct_voice_poll_barge_wav(&wav)); /* Network gap / pre-audio. */
 audible_now=true;for(int i=0;i<200&&!muted;i++)delayms(1);
 assert(interrupted && muted && duplex_open && !rx && !direct_voice_poll_barge_wav(&wav));
 direct_voice_resume_after_playback();speech_now=false;wait_resume();
 for(int i=0;i<100 && !wav;i++){(void)direct_voice_poll_barge_wav(&wav);if(!wav)delayms(1);}
 assert(wav && !memcmp(wav,"RIFF",4) && wav[44]==123 && rx && up && !duplex_open);
 free(wav);wav=NULL;assert(!direct_voice_poll_barge_wav(&wav));end_worker(thread);
 fresh();voice_response=true;
 assert(!pthread_create(&thread,NULL,worker,NULL));assert(direct_voice_pause_for_playback(true,&duplex)==ESP_OK&&duplex);
 audible_now=true;delayms(12);direct_voice_resume_after_playback();wait_resume();assert(!muted && !interrupted && !direct_voice_poll_barge_wav(&wav));end_worker(thread);
 fresh();voice_response=true;read_fault=true;
 assert(!pthread_create(&thread,NULL,worker,NULL));assert(direct_voice_pause_for_playback(true,&duplex)==ESP_OK&&duplex);
 for(int i=0;i<200&&!read_faults;i++)delayms(1);
 assert(read_faults);read_fault=false;audible_now=speech_now=true;delayms(12);
 assert(!muted && !interrupted && duplex_open); /* Fail closed for recognition, not playback. */
 direct_voice_resume_after_playback();wait_resume();end_worker(thread);
 fresh();voice_response=true;
 assert(!pthread_create(&thread,NULL,worker,NULL));assert(direct_voice_pause_for_playback(true,&duplex)==ESP_OK&&duplex);
 audible_now=speech_now=true;for(int i=0;i<200&&!muted;i++)delayms(1);assert(interrupted && muted);
 direct_voice_barge_online(false);direct_voice_resume_after_playback();wait_resume();
 bool discarded=false;for(int i=0;i<100&&!discarded;i++){discarded=direct_voice_poll_barge_wav(&wav);if(!discarded)delayms(1);}
 assert(discarded && !wav && rx && up);end_worker(thread);
 fresh();voice_response=true;duplex_reject=true;
 assert(!pthread_create(&thread,NULL,worker,NULL));assert(direct_voice_pause_for_playback(true,&duplex)==ESP_OK&&!duplex&&!duplex_open&&!rx);
 direct_voice_resume_after_playback();wait_resume();assert(rx&&up);end_worker(thread);
 fresh();voice_response=true;duplex_reject=true;duplex_stuck=true;
 assert(!pthread_create(&thread,NULL,worker,NULL));assert(direct_voice_pause_for_playback(true,&duplex)!=ESP_OK&&!duplex);
 pthread_join(thread,NULL);assert(!up && !rx && !holding);
 /* Delayed worker never grants TX after timeout; stop/restart errors fail closed. */
 fresh();assert(direct_voice_pause_for_playback(false,NULL)==ESP_ERR_TIMEOUT&&rx);assert(playback==REQUEST_RESUME);
 esp_mn_iface_t mn={.clean=clean};voice_barge_t unused={0};assert(service_playback(&mn,NULL,&mic_open,&unused)==ESP_OK&&playback==NORMAL&&up&&!holding);
 fresh();reject_stop=true;assert(!pthread_create(&thread,NULL,worker,NULL));assert(direct_voice_pause_for_playback(false,NULL)!=ESP_OK);pthread_join(thread,NULL);assert(!up&&!holding&&rx&&playback==NORMAL);
 fresh();assert(!pthread_create(&thread,NULL,worker,NULL));assert(direct_voice_pause_for_playback(false,NULL)==ESP_OK&&!rx);reject_start=true;direct_voice_resume_after_playback();pthread_join(thread,NULL);assert(!rx&&!up&&!holding&&playback==NORMAL);
 puts("PASS: actual handoff: simplex isolation, audible barge-in, pre-roll/one WAV after TX release, natural EOF, fail-closed fallback and timeout");}
'''

def main():
    source=(FIRMWARE/'project/main/direct_voice.c').read_text()
    # Compile verbatim production code (not a Python or C reimplementation),
    # limiting SDK doubles to I2S outcome, FreeRTOS ticks and the ASR lock.
    gate=source[source.index('enum { NORMAL, REQUEST_PAUSE'):source.index('static esp_err_t check_model_partition')]
    cleanup=source[source.index('done:\n    direct_asr_source_ready(false);')+len('done:\n'):source.index('    if (mic_open) direct_mic_stop();')]
    with tempfile.TemporaryDirectory(prefix='duck-audio-gate-') as d:
        tmp=Path(d);(tmp/'test.c').write_text(PRELUDE+gate+HARNESS.replace('WORKER_CLEANUP',cleanup))
        subprocess.run([*shlex.split(os.environ.get('CC','cc')),'-std=c11','-D_POSIX_C_SOURCE=200809L','-Wall','-Wextra','-Werror','-pthread','-I',str(FIRMWARE/'project/main'),str(tmp/'test.c'),'-o',str(tmp/'test')],check=True)
        subprocess.run([str(tmp/'test')],check=True,timeout=10)
if __name__=='__main__': main()
