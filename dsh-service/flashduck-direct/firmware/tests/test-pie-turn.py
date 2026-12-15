#!/usr/bin/env python3
"""Compile the actual USB turn sequencer, replacing only network/audio/board adapters."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

MAIN = Path(__file__).resolve().parents[1] / 'project/main'
PORT = MAIN.parents[0] / 'components/duck_agent_port/include'
HARNESS = r'''
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "direct_turn.h"
#include "duck_port.h"
#include "direct_asr.h"
#include "direct_asr_wire.h"
#include "direct_tts.h"
static bool ai=true, got=false, tts_done=false, wake_in_progress=false;
static bool from_wake=false, allow_claim=true;
static unsigned wake_turns;
static uint8_t *expected_wav;
static bool capture=false, voice_done=false, playback_ok=true, voice_interrupted=false;
static bool barge_ready;
static uint8_t *barge_wav;
void direct_voice_barge_online(bool online){(void)online;}
bool direct_voice_poll_barge_wav(uint8_t **wav){
    if(!barge_ready)return false;
    *wav=barge_wav;barge_ready=false;barge_wav=NULL;return true;
}
static unsigned voice_turns, streams_started, cancels;
static int fcode;
static duck_playout_t playout;
static bool claimed, allow_capture=true;
static char previous[16];
static unsigned committed, aborted;
static bool pcm_playing, pcm_done, pcm_stopped;
static unsigned pcm_starts, clips_issued, cached_clip_frees;
static uint8_t *next_pcm, *cached_pcm;
static uint8_t cached_bytes[6];
static int asrs, models, tts, acode, mcode=200;
static char answer[100];
bool direct_app_ai_active(void) { return ai; }
bool direct_voice_wake_in_progress(void) { return wake_in_progress; }
bool duck_port_text_valid(const char *s,size_t n,bool multi) {(void)multi;return s && *s && strlen(s)<=n;}
esp_err_t direct_asr_begin(const char *t) { assert(!strcmp(t,"only-edu")); ++asrs; return ESP_OK; }
bool direct_asr_poll(char *out,size_t n,int *status) { if(!got)return false; got=false; *status=acode;assert(n>=513);strcpy(out,acode==200?"hello":"");return true; }
esp_err_t direct_tts_begin(const char *t,const char *text) { assert(!strcmp(t,"only-edu") && !strcmp(text,"reply"));++tts;return ESP_OK; }
bool direct_tts_poll(esp_err_t *e,int *status) { if(!tts_done)return false;tts_done=false;*e=playback_ok?ESP_OK:ESP_FAIL;*status=200;return true; }
esp_err_t direct_tts_begin_reply_pcm(const duck_voice_clip_t *clip) {
    assert(ai && !capture && !pcm_playing && clip->data && clip->bytes==sizeof(cached_bytes));
    if(next_pcm){
        assert(clip->data==next_pcm && !cached_pcm);
        cached_pcm=next_pcm;next_pcm=NULL;
        for(size_t i=0;i<sizeof(cached_bytes);i++)cached_bytes[i]=(uint8_t)(clips_issued+i);
    }
    assert(clip->data==cached_pcm && !memcmp(clip->data,cached_bytes,sizeof(cached_bytes)));
    ++pcm_starts;
    pcm_playing=true;return ESP_OK;
}
bool direct_tts_poll_reply_pcm(esp_err_t *e,bool *stopped) {
    assert(pcm_playing);
    if(!pcm_done)return false;
    pcm_playing=pcm_done=false;
    *stopped=pcm_stopped;
    *e=playback_ok?ESP_OK:ESP_FAIL;
    pcm_stopped=false;return true;
}
void direct_asr_cancel(void){assert(capture);cancels++;}
void direct_asr_cancel_pending_voice(void){assert(!voice_done);direct_asr_cancel();}
bool duck_port_voice_claim(void){assert(!claimed);claimed=allow_claim;return claimed;}
bool duck_port_voice_finish(const duck_voice_pair_t *p){
    assert(claimed && !capture);claimed=false;
    if(p){assert(p->user_len==1 && p->assistant_len==5 && !strcmp(p->assistant,from_wake?"hush!":"reply"));strcpy(previous,p->user);committed++;}
    else aborted++;
    return true;
}
esp_err_t direct_asr_begin_voice(void) {
    assert(!capture && claimed);
    if(!allow_capture)return ESP_FAIL;
    capture=true;from_wake=false;voice_turns++;return ESP_OK;
}
esp_err_t direct_asr_begin_voice_wav(uint8_t *recording) {
    assert(!capture && claimed && recording==expected_wav && recording[44]==0x65);
    if(!allow_capture)return ESP_FAIL;
    free(recording);expected_wav=NULL;
    capture=true;from_wake=true;wake_turns++;return ESP_OK;
}
bool direct_asr_poll_voice(duck_voice_result_t **out,int *status,bool *interrupted) {
    assert(capture);if(!voice_done)return false;
    capture=false;voice_done=false;*status=fcode;*out=NULL;
    *interrupted=voice_interrupted;voice_interrupted=false;
    if(fcode==200){*out=calloc(1,sizeof(**out));assert(*out);
       (*out)->playout=playout;
       (*out)->text.user_len=1;(*out)->text.user[0]=(uint8_t)(from_wake?'W':'0'+voice_turns);
       (*out)->text.assistant_len=5;memcpy((*out)->text.assistant,from_wake?"hush!":"reply",5);
       assert(!next_pcm);++clips_issued;
       next_pcm=malloc(sizeof(cached_bytes));assert(next_pcm);
       for(size_t i=0;i<sizeof(cached_bytes);i++)next_pcm[i]=(uint8_t)(clips_issued+i);
       (*out)->clip=(duck_voice_clip_t){.data=next_pcm,.bytes=sizeof(cached_bytes)};
    }
    return true;
}
static void start_stream(void){
    assert(claimed && capture && !voice_done);streams_started++;
    direct_turn_tick(true);assert(claimed && capture);
}
esp_err_t duck_port_submit(const char *s) { assert(!strcmp(s,"hello")); ++models;return ESP_OK; }
int duck_port_last_status(void) {return mcode;}
char *duck_port_take_reply(void) { if(!*answer)return NULL;char *s=malloc(strlen(answer)+1);strcpy(s,answer);answer[0]=0;return s; }
static void complete_asr(int status) {got=true;acode=status;direct_turn_tick(true);}
static void complete_model(int status) { mcode=status;strcpy(answer,"reply");direct_turn_tick(true); }
static void finish_pcm(bool success,bool stopped,bool online) {
    assert(pcm_playing);playback_ok=success;pcm_stopped=stopped;pcm_done=true;direct_turn_tick(online);
    assert(!pcm_playing && !pcm_done);
}
static void finish_transport(int status,bool online) {
    voice_done=true;fcode=status;direct_turn_tick(online);assert(!voice_done && !next_pcm);
}
static void finish_voice(int status,bool online) {
    finish_transport(status,online);
    if(pcm_playing)finish_pcm(true,false,online);
}
static void finish_play(bool success) {playback_ok=success;tts_done=true;direct_turn_tick(true);}
static uint8_t *sample_wav(void) {
    uint8_t *recording=calloc(1,DUCK_ASR_WAV_SIZE);assert(recording);
    duck_asr_wav_header(recording);recording[44]=0x65;return recording;
}
void fixture_free(void *p) {
    if(p && p==expected_wav){
        for(size_t i=0;i<DUCK_ASR_WAV_SIZE;i++)assert(expected_wav[i]==0);
        expected_wav=NULL;
    }
    if(p && (p==cached_pcm || p==next_pcm)){
        const uint8_t *pcm=p;
        for(size_t i=0;i<sizeof(cached_bytes);i++)assert(pcm[i]==0);
        if(p==cached_pcm){cached_pcm=NULL;++cached_clip_frees;}
        else next_pcm=NULL;
    }
    free(p);
}
int main(void) {
    assert(!direct_turn_wake_audio_available() && !direct_turn_wake_audio_busy());
    assert(!direct_turn_offer_remote_replay());
    uint8_t *before_init=sample_wav();assert(!direct_turn_offer_wake_wav(before_init));free(before_init);
    direct_turn_init(NULL);
    allow_capture=false;direct_turn_line("talk",false,true);assert(!capture && !claimed && aborted==1);allow_capture=true;
    direct_turn_line("listen",false,true);assert(!asrs && !models && !tts);
    direct_turn_line("talk",false,false);assert(!capture);
    direct_turn_line("talk",false,true);direct_turn_line("talk",false,true);direct_turn_line("chat hello",false,true);
    assert(capture && voice_turns==1 && !models && !asrs && !tts && !streams_started);
    start_stream();assert(!committed);
    direct_turn_line("talk",false,true);assert(voice_turns==1);finish_transport(200,true);
    assert(pcm_playing && !capture && claimed && !committed && pcm_starts==1);
    assert(direct_turn_wake_audio_busy() && !direct_turn_offer_remote_replay());
    finish_pcm(true,true,true);
    assert(!strcmp(previous,"1") && committed==1 && !claimed && !direct_turn_failed());
    direct_turn_line("speak",false,true);assert(!tts);
    direct_turn_init("only-edu");
    direct_turn_line("speak",false,true);assert(tts==1);finish_play(true);
    direct_turn_line("talk",false,true);start_stream();finish_voice(0,true); /* Mid-stream failure. */
    assert(voice_turns==2 && streams_started==2 && committed==1 && aborted==2 && direct_turn_failed());
    direct_turn_line("speak",false,true);assert(tts==1);
    direct_turn_line("talk",false,true);finish_voice(409,true);assert(voice_turns==3 && streams_started==2 && aborted==3);
    direct_turn_line("talk",false,true);finish_voice(0,true); /* Failure before any audio. */
    assert(voice_turns==4 && streams_started==2 && aborted==4);
    direct_turn_line("talk",false,true);start_stream();direct_turn_tick(false);finish_voice(0,false); /* Offline before a complete reply. */
    assert(voice_turns==5 && cancels==1 && streams_started==3 && aborted==5 && committed==1 && !strcmp(previous,"1") && !models && !asrs && tts==1);
    direct_turn_line("listen",false,true);complete_asr(200);complete_model(200);assert(asrs==1 && models==1 && tts==1);
    direct_turn_line("speak",false,true);assert(tts==2);finish_play(true);
    direct_turn_line("listen",false,true);complete_asr(401);assert(asrs==2 && models==1 && direct_turn_failed());
    ai=false;direct_turn_line("talk",false,true);assert(!capture);ai=true;
    direct_turn_line("talk",false,true);start_stream();finish_voice(200,true);assert(committed==2 && !strcmp(previous,"6"));
    direct_turn_line("talk",false,true);finish_voice(403,true);
    const int auth_errors[]={401,403,503};
    for(size_t i=0;i<sizeof(auth_errors)/sizeof(*auth_errors);i++) {
        direct_turn_line("chat hello",false,true);complete_model(auth_errors[i]);assert(direct_turn_failed());
        const int before=models;
        direct_turn_tick(true);assert(models==before); /* No automatic replay. */
    }
    direct_turn_line("chat hello",false,true);complete_model(200);assert(models==5 && !direct_turn_failed());
    direct_turn_line("listen",false,true);complete_asr(200);complete_model(200);assert(asrs==3 && models==6);

    wake_in_progress=true;direct_turn_line("talk",false,true);assert(voice_turns==7 && !capture);wake_in_progress=false;
    direct_turn_tick(false);assert(!direct_turn_wake_audio_available() && !direct_turn_wake_audio_busy());
    direct_turn_tick(true);assert(direct_turn_wake_audio_available() && !direct_turn_wake_audio_busy());
    assert(!direct_turn_offer_wake_wav(NULL));
    expected_wav=sample_wav();assert(direct_turn_offer_wake_wav(expected_wav));
    uint8_t *rejected=sample_wav();assert(!direct_turn_offer_wake_wav(rejected) && rejected[44]==0x65);free(rejected);
    assert(direct_turn_wake_audio_busy());direct_turn_line("talk",false,true);assert(voice_turns==7 && !capture);
    direct_turn_tick(false);assert(!expected_wav && !wake_turns && !direct_turn_wake_audio_busy());
    direct_turn_tick(true);expected_wav=sample_wav();assert(direct_turn_offer_wake_wav(expected_wav));
    allow_claim=false;direct_turn_tick(true);allow_claim=true;assert(!expected_wav && !wake_turns);
    expected_wav=sample_wav();assert(direct_turn_offer_wake_wav(expected_wav));
    allow_capture=false;direct_turn_tick(true);allow_capture=true;assert(!expected_wav && !wake_turns && !claimed);
    expected_wav=sample_wav();assert(direct_turn_offer_wake_wav(expected_wav));
    direct_turn_tick(true);assert(capture && claimed && !expected_wav && wake_turns==1 && voice_turns==7 && direct_turn_wake_audio_busy());
    start_stream();assert(claimed && direct_turn_wake_audio_busy());
    finish_voice(200,true);assert(!capture && !claimed && direct_turn_wake_audio_available() && !direct_turn_failed() && !strcmp(previous,"W"));
    direct_turn_line("speak",false,true);assert(tts==3);finish_play(true); /* Only the last USB reply can be replayed. */
    expected_wav=sample_wav();assert(direct_turn_offer_wake_wav(expected_wav));direct_turn_tick(true);
    direct_turn_tick(false);finish_voice(0,false);assert(!claimed && !capture && !expected_wav && wake_turns==2 && cancels==2);
    assert(!direct_turn_wake_audio_available() && !direct_turn_wake_audio_busy());
    direct_turn_tick(true);assert(wake_turns==2 && direct_turn_wake_audio_available()); /* no replay */

    unsigned committed_before=committed;
    for(int order=0;order<2;order++) {
        direct_turn_line("talk",false,true);start_stream();
        expected_wav=sample_wav();barge_wav=expected_wav;barge_ready=order==0;
        voice_interrupted=true;finish_voice(0,true);
        assert(!capture && claimed && committed==committed_before);
        direct_turn_tick(true);
        if(order==1) {
            assert(!capture && claimed && expected_wav);
            direct_turn_line("talk",false,true);assert(!capture);
            barge_ready=true;direct_turn_tick(true);
        }
        assert(capture && claimed && !expected_wav);
        finish_voice(200,true);assert(committed==++committed_before && !claimed && !capture);
    }
    direct_turn_line("talk",false,true);start_stream();
    direct_turn_tick(false); /* Transport may still be unwinding when network drops. */
    voice_interrupted=true;finish_voice(0,true);
    direct_turn_tick(true);
    expected_wav=sample_wav();barge_wav=expected_wav;barge_ready=true;
    direct_turn_tick(true);
    assert(!expected_wav && !claimed && !capture && committed==committed_before);
    direct_turn_line("talk",false,true);start_stream();
    voice_interrupted=true;finish_voice(0,true);barge_ready=true;direct_turn_tick(true);
    assert(!claimed && !capture && committed==committed_before && direct_turn_failed());

    /* Authenticated BLE voice admission shares the same single turn slot. */
    const unsigned remote_before = voice_turns;
    direct_turn_tick(false);
    assert(!direct_turn_offer_remote_voice());
    direct_turn_tick(true);
    wake_in_progress=true;
    assert(!direct_turn_offer_remote_voice());
    wake_in_progress=false;
    assert(direct_turn_offer_remote_voice());
    direct_turn_tick(false); /* Drop a reservation if Wi-Fi vanished before capture. */
    assert(!capture && !claimed && !direct_turn_offer_remote_voice());
    direct_turn_tick(true);
    assert(direct_turn_offer_remote_voice());
    assert(!direct_turn_offer_remote_voice());
    direct_turn_line("talk",false,true);
    assert(!capture && !claimed);
    direct_turn_tick(true);
    assert(capture && claimed && voice_turns == remote_before + 1);
    assert(!direct_turn_offer_remote_voice());
    finish_voice(200,true);
    assert(!capture && !claimed && committed == committed_before + 1);

    /* A physical ATVV hold excludes other producers without using the board mic. */
    direct_turn_tick(false);
    assert(!direct_turn_begin_remote_capture());
    direct_turn_tick(true);
    wake_in_progress=true;
    assert(!direct_turn_begin_remote_capture());
    wake_in_progress=false;
    assert(direct_turn_begin_remote_capture() && direct_turn_remote_capture_active());
    assert(!direct_turn_begin_remote_capture() && !direct_turn_offer_remote_voice());
    rejected=sample_wav();assert(!direct_turn_offer_wake_wav(rejected));free(rejected);
    direct_turn_line("talk",false,true);
    direct_turn_tick(true);
    assert(!capture && !claimed && direct_turn_remote_capture_active());
    assert(direct_turn_end_remote_capture(NULL) && direct_turn_wake_audio_available());
    assert(!direct_turn_wav_pending());
    assert(direct_turn_begin_remote_capture());
    direct_turn_tick(false);
    assert(!direct_turn_remote_capture_active() && !direct_turn_end_remote_capture(NULL));
    direct_turn_tick(true);
    assert(direct_turn_begin_remote_capture());
    const unsigned wake_before=wake_turns;
    expected_wav=sample_wav();assert(direct_turn_end_remote_capture(expected_wav));
    assert(!direct_turn_remote_capture_active() && !direct_turn_offer_remote_voice());
    assert(direct_turn_wav_pending());
    direct_turn_tick(true);
    assert(direct_turn_wav_pending());
    assert(capture && claimed && !expected_wav && wake_turns==wake_before+1 && voice_turns==remote_before+1);
    const unsigned atvv_committed=committed, atvv_aborted=aborted;
    finish_voice(502,true);
    assert(!direct_turn_wav_pending());
    assert(!capture && !claimed && committed==atvv_committed && aborted==atvv_aborted+1);
    assert(direct_turn_failed() && direct_turn_wake_audio_available());
    for(int i=0;i<3;i++)direct_turn_tick(true);
    assert(!capture && !claimed && wake_turns==wake_before+1 && voice_turns==remote_before+1);

    /* If the link to the service drops after STOP but before consumption,
       wipe the queued ATVV recording. Reconnection must not replay it. */
    assert(direct_turn_begin_remote_capture());
    expected_wav=sample_wav();assert(direct_turn_end_remote_capture(expected_wav));
    direct_turn_tick(false);
    assert(!expected_wav && !capture && !claimed && !direct_turn_wake_audio_available());
    direct_turn_tick(true);
    assert(wake_turns==wake_before+1 && direct_turn_wake_audio_available());

    /* Only a fresh ATVV recording can start the next turn. */
    assert(direct_turn_begin_remote_capture());
    expected_wav=sample_wav();assert(direct_turn_end_remote_capture(expected_wav));
    direct_turn_tick(true);
    assert(capture && claimed && !expected_wav && wake_turns==wake_before+2 && voice_turns==remote_before+1);
    assert(!direct_turn_failed() && committed==atvv_committed);
    finish_voice(200,true);
    assert(!capture && !claimed && committed==atvv_committed+1 && aborted==atvv_aborted+1);
    ai=false;
    assert(!direct_turn_offer_remote_voice());
    ai=true;

    /* A local scan can dismiss an old error without retrying a cloud request
     * or interfering with any new one, including a new failure. */
    const int models_before_dismiss = models;
    direct_turn_line("chat hello",false,true);complete_model(503);
    assert(direct_turn_failed());
    direct_turn_dismiss_failure();
    direct_turn_tick(true);
    assert(!direct_turn_failed() && models == models_before_dismiss + 1);
    assert(direct_turn_wake_audio_available());
    direct_turn_line("chat hello",false,true);
    direct_turn_dismiss_failure();complete_model(503);
    assert(direct_turn_failed() && models == models_before_dismiss + 2);

    /* A fully buffered response still plays if Wi-Fi drops just before the
       phase transition. Stop it without aborting history or losing the clip. */
    const int old_asrs=asrs, old_models=models, old_tts=tts;
    const unsigned old_committed=committed, old_aborted=aborted, old_clips=clips_issued;
    const unsigned old_starts=pcm_starts, old_frees=cached_clip_frees, old_voice=voice_turns, old_cancels=cancels;
    direct_turn_line("talk",false,true);start_stream();finish_transport(200,false);
    assert(pcm_starts==old_starts+1 && clips_issued==old_clips+1 && cached_clip_frees==old_frees+1);
    assert(voice_turns==old_voice+1 && cancels==old_cancels && claimed && pcm_playing);
    finish_pcm(true,true,false); /* Stop succeeded and released the speaker. */
    assert(!claimed && committed==old_committed+1 && aborted==old_aborted && !direct_turn_failed());
    assert(!direct_turn_wake_audio_available() && !direct_turn_wake_audio_busy());
    assert(memcmp(cached_pcm,cached_bytes,sizeof(cached_bytes))==0);

    ai=false;assert(!direct_turn_offer_remote_replay());ai=true;
    for(unsigned i=0;i<2;i++){
        assert(direct_turn_offer_remote_replay() && !direct_turn_offer_remote_replay());
        direct_turn_tick(false);
        assert(!claimed && !capture && pcm_playing && !direct_turn_offer_remote_replay());
        assert(pcm_starts==old_starts+2+i);
        finish_pcm(true,i==0,false);
        assert(!direct_turn_failed() && !direct_turn_wake_audio_busy());
        assert(asrs==old_asrs && models==old_models && tts==old_tts);
        assert(voice_turns==old_voice+1 && clips_issued==old_clips+1);
        assert(committed==old_committed+1 && aborted==old_aborted && cached_clip_frees==old_frees+1);
    }
    direct_turn_tick(true);assert(direct_turn_wake_audio_available());

    /* A failed turn that never delivers PCM must not evict a playable reply. */
    direct_turn_line("talk",false,true);finish_voice(0,true);
    assert(direct_turn_failed() && cached_clip_frees==old_frees+1);
    assert(direct_turn_offer_remote_replay());direct_turn_tick(false);finish_pcm(true,false,false);
    assert(!direct_turn_failed() && committed==old_committed+1 && aborted==old_aborted+1);
    assert(pcm_starts==old_starts+4 && clips_issued==old_clips+1 && cached_clip_frees==old_frees+1);

    /* A TX teardown fault is a real failure even if a key requested stop. */
    assert(direct_turn_offer_remote_replay());direct_turn_tick(true);finish_pcm(false,true,true);
    assert(direct_turn_failed() && !direct_turn_wake_audio_busy() && committed==old_committed+1);
    /* A completed stream has already sounded. Only a fresh local replay can
       start the buffered player and it must never commit a second turn. */
    playout=DUCK_STREAM_PLAYED;
    const unsigned starts=pcm_starts;
    direct_turn_line("talk",false,true);start_stream();
    voice_done=true;fcode=200;direct_turn_tick(true);
    assert(!claimed && !pcm_playing && pcm_starts==starts && committed==old_committed+2);
    assert(direct_turn_offer_remote_replay());direct_turn_tick(false);
    assert(pcm_starts==starts+1 && pcm_playing && !next_pcm);
    finish_pcm(true,false,false);assert(committed==old_committed+2);
}
'''


def main():
    with tempfile.TemporaryDirectory(prefix='duck-pie-turn-') as tmp:
        tmp = Path(tmp)
        (tmp / 'esp_err.h').write_text('#pragma once\ntypedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_FAIL -1\n#define ESP_ERR_INVALID_STATE 0x103\n')
        (tmp / 'turn.c').write_text(HARNESS)
        binary = tmp / 'turn'
        obj = tmp / 'sequencer.o'
        cc = [*shlex.split(os.environ.get('CC','cc')), '-std=c11','-Wall','-Wextra','-Werror',
              '-I',str(tmp),'-I',str(MAIN),'-I',str(PORT)]
        subprocess.run([*cc,'-Dfree=fixture_free','-c',str(MAIN/'direct_turn.c'),'-o',str(obj)],check=True)
        subprocess.run([*cc,str(tmp/'turn.c'),str(obj),'-o',str(binary)],check=True)
        run = subprocess.run([str(binary)],capture_output=True,text=True)
        assert run.returncode == 0, run.stdout + run.stderr
        assert 'duck.transcript: 1' in run.stdout and 'duck.reply: reply' in run.stdout
        assert 'ASR: user access token invalid or expired (HTTP 401)' in run.stdout
        assert 'Responses: device authorization rejected' in run.stdout
        assert 'Responses: device not authorized' in run.stdout and 'Voice turn: device not authorized' in run.stdout
        assert 'Responses: device authorization or model service temporarily unavailable (HTTP 503)' in run.stdout
        assert run.stdout.count('duck.error: Voice turn: service, input, connection or local processing failed (HTTP 502); not retried') == 1
    assert 'duck.transcript: W' not in run.stdout and 'hush!' not in run.stdout
    assert run.stdout.count('duck.tts: stopped\n') == 3
    print('PASS: single USB/wake/ATVV turn slot, offline wipe, no 502 retry, fresh capture recovery, serial privacy; intentional PCM stop commits text once and preserves offline replay without new cloud/history')

if __name__ == '__main__': main()
