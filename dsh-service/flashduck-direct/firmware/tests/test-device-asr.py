#!/usr/bin/env python3
"""Run production ASR state/transport/strict JSON parser; mock HTTP, RNG and RTOS (no hardware or live endpoint)."""
import argparse
import os
from pathlib import Path
import runpy
import shlex
import subprocess
import tempfile

FIRMWARE = Path(__file__).resolve().parents[1]
MAIN = FIRMWARE / 'project' / 'main'
PORT = MAIN.parents[0] / 'components' / 'duck_agent_port'

HARNESS = r'''
#define duck_port_voice_run fixture_voice_run
#include "direct_asr.c"
#undef duck_port_voice_run
#include <assert.h>
static void (*run_worker)(void *);
static void *worker_arg;
static unsigned waits;
static bool ai=true,complete=true,chunked=false,dup_mime=false,task_fail=false;
static const char *reply="{\"text\":\"你好\"}", *mime="application/json; charset=utf-8";
static int status=200,posts=0,opens=0,cleanups=0,io_fail_at=0,lock_count=0,headers=0;
static size_t wr=0,rd=0,reqbytes=0; static int64_t clock_us;
static char edu[DUCK_TOKEN_MAX+1], key[37], previous_key[37], boundary[48];
static uint8_t wire[DUCK_ASR_WAV_SIZE+1024];static esp_http_client_config_t config;
bool direct_app_ai_active(void){return ai;}
bool duck_port_text_valid(const char *text,size_t limit,bool multi){(void)multi;if(!text||!*text||strlen(text)>limit)return false;for(;*text;text++)if((unsigned char)*text<32)return false;return true;}
int64_t esp_timer_get_time(void){return clock_us;}
void esp_fill_random(void *p,size_t n){static uint8_t seed=1;assert(n==16);memset(p,seed++,n);}
esp_err_t duck_port_voice_history(char *b,size_t n){(void)b;(void)n;assert(0);return ESP_FAIL;}
esp_err_t context_build_system_prompt(char *b,size_t n){(void)b;(void)n;assert(0);return ESP_FAIL;}
const char *tool_registry_get_tools_json(void){assert(0);return NULL;}
esp_err_t tool_registry_execute(const char *a,const char *b,char *c,size_t n){(void)a;(void)b;(void)c;(void)n;assert(0);return ESP_FAIL;}
int esp_crt_bundle_attach(void *a){(void)a;return 0;}
void *xSemaphoreCreateMutex(void){return (void*)1;}
int xSemaphoreTake(void *s,unsigned t){assert(s && t && lock_count==0);lock_count=1;return 1;}
int xSemaphoreGive(void *s){assert(s && lock_count==1);lock_count=0;return 1;}
int xTaskCreate(void (*fn)(void *),const char *name,unsigned stack,void *arg,int pri,void **handle){(void)name;(void)pri;assert(lock_count==1 && !run_worker);assert(stack==(voice_turn ? 12288u : 8192u));if(task_fail)return 0;run_worker=fn;worker_arg=arg;*handle=(void*)2;return 1;}
unsigned uxTaskGetStackHighWaterMark(void *task){assert(!task);return 4096;}
void vTaskDelete(void *task){assert(!task);}
void xTaskNotifyGive(void *task){assert(task==(void*)2);}
int ulTaskNotifyTake(int clear,unsigned ticks){assert(clear && ticks==7000);waits++;return 1;}
static void run(void){void (*fn)(void *)=run_worker;assert(fn);run_worker=NULL;fn(worker_arg);}
static int voice_runs;
static bool cancel_voice, interrupt_voice;
static uint8_t *expected_classified;
int direct_voice_exchange(const char *t,const char *j,const char *c,uint8_t **a,bool (*active)(int64_t),int64_t deadline,duck_voice_step_t *step,duck_voice_metadata_t check,void *context){
    (void)t;(void)j;(void)c;(void)a;(void)active;(void)deadline;(void)step;(void)check;(void)context;assert(0);return 0;
}
int fixture_voice_run(uint8_t **audio,bool (*active)(int64_t),duck_voice_exchange_t exchange,duck_voice_result_t **out){
   assert(!token && exchange==direct_voice_exchange && *audio==wav && active(clock_us+1));
   assert(!memcmp(*audio,"RIFF",4));
   if(expected_classified){
       assert(*audio==expected_classified && (*audio)[44]==0x52 && (*audio)[45]==0x64);
       for(size_t i=46;i<DUCK_ASR_WAV_SIZE;i++)assert(!(*audio)[i]);
       expected_classified=NULL;
   }
   assert(!direct_asr_hold_for_playback(false) && !direct_asr_hold_for_playback(true));
   free(*audio);*audio=NULL;voice_runs++;
   assert(!direct_asr_hold_for_playback(false) && direct_asr_hold_for_playback(true));
   direct_asr_source_paused();assert(!source_up && active(clock_us+1));
   if(cancel_voice){direct_asr_cancel();assert(!active(clock_us+1));}
   if(interrupt_voice){
       assert(direct_asr_interrupt_playback() && !direct_asr_interrupt_playback() && !active(clock_us+1));
   }
   direct_asr_source_ready(true);
   direct_asr_release_playback();
   *out=calloc(1,sizeof(**out));assert(*out);
   return 200;
}
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *s){assert(!strcmp(s->url,"https://pie.meetlife.com.cn/pi-api/api/asr/transcriptions"));assert(s->method==HTTP_METHOD_POST && s->disable_auto_redirect && s->max_authorization_retries==-1 && s->crt_bundle_attach==esp_crt_bundle_attach && s->transport_type==HTTP_TRANSPORT_OVER_SSL); config=*s;posts++;headers=0;wr=0;rd=0;return (void*)3;}
esp_err_t esp_http_client_set_header(esp_http_client_handle_t c,const char *name,const char *value){assert(c==(void*)3);if(!strcmp(name,"Authorization")){assert(!strncmp(value,"Bearer ",7) && !strcmp(value+7,edu) && config.buffer_size_tx>(int)strlen(value));headers|=1;}else if(!strcmp(name,"Content-Type")){const char *part="multipart/form-data; boundary=";assert(!strncmp(value,part,strlen(part)) && strlen(value+strlen(part))<sizeof(boundary));strcpy(boundary,value+strlen(part));headers|=2;}else if(!strcmp(name,"Idempotency-Key")){assert(strlen(value)==36 && value[14]=='4' && strchr("89ab",value[19]) && strcmp(value,previous_key));for(size_t i=0;i<36;i++)assert(i==8||i==13||i==18||i==23 ? value[i]=='-' : strchr("0123456789abcdef",value[i])!=NULL);strcpy(key,value);strcpy(previous_key,value);headers|=4;}else if(!strcmp(name,"Accept")){assert(!strcmp(value,"application/json"));headers|=8;} else assert(!"unexpected header");return ESP_OK;}
esp_err_t esp_http_client_open(esp_http_client_handle_t c,int n){(void)c;assert(headers==15 && n>0 && (size_t)n<=sizeof(wire));reqbytes=(size_t)n;opens++;return io_fail_at==1?ESP_FAIL:ESP_OK;}
int esp_http_client_write(esp_http_client_handle_t c,const char *p,int n){(void)c;assert(n>0);if(io_fail_at==2)return -1;int k=n>97?97:n;assert(wr+(size_t)k<=reqbytes);memcpy(wire+wr,p,k);wr+=k;if(io_fail_at==5)direct_asr_cancel();return k;}
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t c){(void)c;assert(wr==reqbytes);if(io_fail_at==3)return -1;esp_http_client_event_t e={.event_id=HTTP_EVENT_ON_HEADER,.user_data=config.user_data,.header_key="content-type",.header_value=(char*)mime};if(mime){config.event_handler(&e);if(dup_mime)config.event_handler(&e);}return chunked?0:(int64_t)strlen(reply);}
int esp_http_client_get_status_code(esp_http_client_handle_t c){(void)c;return status;}
int esp_http_client_read(esp_http_client_handle_t c,char *p,int n){(void)c;if(io_fail_at==4)return -1;size_t k=strlen(reply)-rd;if(k>(size_t)n)k=n;memcpy(p,reply+rd,k);rd+=k;return(int)k;}
bool esp_http_client_is_complete_data_received(esp_http_client_handle_t c){(void)c;return complete;}
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t c){(void)c;cleanups++;return ESP_OK;}
static void result_is(int expected){char out[513]="sentinel";int code=-99;assert(!direct_asr_poll(out,2,&code));assert(direct_asr_poll(out,sizeof(out),&code) && code==expected);assert(expected==200 ? !strcmp(out,"你好") : !out[0]);assert(!direct_asr_poll(out,sizeof(out),&code));assert(!wav && !token);}
static void fill(void){static int16_t samples[320]; for(size_t i=0;i<320;i++)samples[i]=(-1234);direct_asr_feed(samples,320);for(int i=0;i<6;i++)direct_asr_feed(samples,320);assert(used==0);for(size_t i=0;i<320;i++)samples[i]=0x1234; for(int i=0;i<200;i++)direct_asr_feed(samples,320);assert(phase==QUEUED && used==64000);}
static void turn(int expected){int old=posts;assert(direct_asr_begin(edu)==ESP_OK);assert(!direct_asr_hold_for_playback(false));fill();run();result_is(expected);assert(posts==old+1 && opens==posts && cleanups==posts);}
static void validate_wire(void){const char *head=(const char*)wire; const char *mark=strstr(head,"Content-Type: audio/wav\r\n\r\n");assert(mark && strstr(head,"name=\"language\"\r\n\r\nzh\r\n") && strstr(head,"name=\"response_format\"\r\n\r\njson\r\n") && strstr(head,"name=\"audio\"; filename=\"audio.wav\"") && !strstr(head,"name=\"model\"") && !strstr(head,"Bearer"));const uint8_t *w=(const uint8_t*)(mark+strlen("Content-Type: audio/wav\r\n\r\n"));const uint8_t hdr[44]={'R','I','F','F',0x24,0xf4,1,0,'W','A','V','E','f','m','t',' ',16,0,0,0,1,0,1,0,0x80,0x3e,0,0,0,0x7d,0,0,2,0,16,0,'d','a','t','a',0,0xf4,1,0};assert(!memcmp(w,hdr,44));for(unsigned i=0;i<64000;i++)assert(w[44+i*2]==0x34 && w[45+i*2]==0x12);char end[64];int tail=snprintf(end,sizeof(end),"\r\n--%s--\r\n",boundary);assert(reqbytes==(size_t)(w-wire)+128044+(size_t)tail && !memcmp(w+128044,end,tail));}
int main(void){memset(edu,'X',sizeof(edu)-1);assert(direct_asr_init()==ESP_OK);assert(direct_asr_begin(edu)==ESP_ERR_INVALID_STATE);direct_asr_source_ready(true);ai=false;assert(direct_asr_begin(edu)==ESP_ERR_INVALID_STATE);ai=true;
 assert(direct_asr_begin("bad\r\n") == ESP_ERR_INVALID_ARG);assert(direct_asr_hold_for_playback(false));assert(direct_asr_begin(edu)==ESP_ERR_INVALID_STATE);direct_asr_release_playback();int16_t sample=0x6452;direct_asr_feed(&sample,1);assert(!wav && !posts);
 assert(direct_asr_begin(edu)==ESP_OK && direct_asr_begin(edu)==ESP_ERR_INVALID_STATE);direct_asr_feed(&sample,1);direct_asr_cancel();run();result_is(0);assert(!posts);
 assert(direct_asr_begin(edu)==ESP_OK);fill();direct_asr_source_ready(false);run();result_is(0);assert(!posts);direct_asr_source_ready(true);
 assert(direct_asr_begin(edu)==ESP_OK);run();result_is(0);assert(!posts); /* capture watchdog, no PCM */
 assert(direct_asr_begin(edu)==ESP_OK);fill();ai=false;run();result_is(0);assert(!posts);ai=true;
 task_fail=true;assert(direct_asr_begin(edu)==ESP_ERR_NO_MEM && !wav);task_fail=false;
 turn(200);validate_wire();chunked=true;turn(200);validate_wire();chunked=false;
 int codes[]={302,401,403,409,429,503};for(unsigned i=0;i<sizeof(codes)/sizeof(*codes);i++){status=codes[i];turn(status);assert(!rd);}status=200;
 const char *bad[]={"null","{}","{\"data\":{\"text\":\"hidden\"}}","{\"text\":\"\"}","{\"text\":\" \"}","{\"text\":\"aa\\u0000x\"}","{\"text\":\"one\",\"text\":\"two\"}","{\"text\":\"ok\"} trailing"};for(size_t i=0;i<sizeof(bad)/sizeof(*bad);i++){reply=bad[i];turn(0);}char large[BODY_LIMIT+2];memset(large,'x',sizeof(large)-1);large[sizeof(large)-1]=0;reply=large;turn(0);chunked=true;turn(0);chunked=false;
 char too_long[540];memset(too_long,'x',sizeof(too_long));memcpy(too_long,"{\"text\":\"",9);strcpy(too_long+9+513,"\"}");reply=too_long;turn(0);
 reply="{\"text\":\"你好\"}";mime="text/html";turn(0);mime="application/json";dup_mime=true;turn(0);dup_mime=false;complete=false;turn(0);complete=true;
 for(io_fail_at=1;io_fail_at<=5;io_fail_at++)turn(0);
  for(int i=0;i<4;i++){
    int before=posts; cancel_voice=i==1; interrupt_voice=i==3;
    assert(!direct_asr_interrupt_playback());
    assert(direct_asr_begin_voice()==ESP_OK);fill();run();
    assert(!direct_asr_hold_for_playback(false));
    char wrong[513];int http;
    assert(!direct_asr_poll(wrong,sizeof(wrong),&http));
    direct_asr_cancel_pending_voice(); /* DONE remains available after link loss. */
    if(i==2) direct_asr_cancel(); /* Explicit cancellation still clears DONE. */
    duck_voice_result_t *voice=NULL;
    bool was_interrupted=false;
    assert(direct_asr_poll_voice(&voice,&http,&was_interrupted));
    assert(http==(i?0:200) && (voice!=NULL)==!i && posts==before);
    assert(was_interrupted==(i==3));
    duck_voice_result_free(voice);
    assert(voice_runs==i+1);
    assert(!direct_asr_poll_voice(&voice,&http,&was_interrupted) && direct_asr_hold_for_playback(false));
    direct_asr_release_playback();
  }
  interrupt_voice=false;
  uint8_t *recording=calloc(1,DUCK_ASR_WAV_SIZE);assert(recording);
  assert(direct_asr_begin_voice_wav(NULL)==ESP_ERR_INVALID_ARG);
  assert(direct_asr_begin_voice_wav(recording)==ESP_ERR_INVALID_ARG);
  duck_asr_wav_header(recording);duck_asr_u16(recording+44,0x6452);
  assert(direct_asr_hold_for_playback(false));
  assert(direct_asr_begin_voice_wav(recording)==ESP_ERR_INVALID_STATE);
  direct_asr_release_playback();
  task_fail=true;assert(direct_asr_begin_voice_wav(recording)==ESP_ERR_NO_MEM && !wav);task_fail=false;
  expected_classified=recording;const unsigned waits_before=waits;
  assert(direct_asr_begin_voice_wav(recording)==ESP_OK && phase==QUEUED && used==DUCK_ASR_SAMPLES);
  assert(!direct_asr_hold_for_playback(false));assert(direct_asr_begin_voice()==ESP_ERR_INVALID_STATE);
  int16_t unrelated=0x1234;direct_asr_feed(&unrelated,1);run();
  assert(!expected_classified && voice_runs==5 && waits==waits_before);
  duck_voice_result_t *voice=NULL;int code=-1;bool was_interrupted=true;
  assert(direct_asr_poll_voice(&voice,&code,&was_interrupted) && code==200 && voice && !was_interrupted);
  duck_voice_result_free(voice);
  puts("PASS: actual ASR legacy wire/parser and classified padded WAV ownership; one voice upload, cancellation and exclusive playback only after WAV upload; mocked HTTP/RTOS.");}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cjson', type=Path, default=FIRMWARE/'project/managed_components/espressif__cjson', help='managed cJSON component or its cJSON source dir')
    cj = parser.parse_args().cjson.resolve()
    if not (cj/'cJSON.c').is_file(): cj = cj/'cJSON'
    if not (cj/'cJSON.c').is_file(): parser.error('pass --cjson /path/to/espressif__cjson after dependency setup')
    headers = dict(runpy.run_path(str(PORT/'test-provider.py'))['HEADERS'])
    headers.update({
        'freertos/FreeRTOS.h': '#pragma once\n#define pdTRUE 1\n#define pdPASS 1\n#define pdMS_TO_TICKS(n) (n)\n#define portMAX_DELAY (~0U)\n',
        'freertos/semphr.h': 'typedef void *SemaphoreHandle_t; void *xSemaphoreCreateMutex(void);int xSemaphoreTake(void*,unsigned); int xSemaphoreGive(void*);',
        'freertos/task.h': 'typedef void *TaskHandle_t; int xTaskCreate(void(*)(void*),const char*,unsigned,void*,int,void**);void vTaskDelete(void*);void xTaskNotifyGive(void*); int ulTaskNotifyTake(int,unsigned);unsigned uxTaskGetStackHighWaterMark(void*);',
        'esp_log.h': '#include <stdio.h>\n#define ESP_LOGI(t, ...) do { (void)(t); if (0) printf(__VA_ARGS__); } while (0)\n#define ESP_LOGW ESP_LOGI',
    })
    with tempfile.TemporaryDirectory(prefix='duck-asr-test-') as d:
        tmp = Path(d)
        for name, body in headers.items():
            path = tmp/name; path.parent.mkdir(parents=True, exist_ok=True); path.write_text(body)
        (tmp/'test.c').write_text(HARNESS)
        cc = shlex.split(os.environ.get('CC', 'cc'))
        subprocess.run([*cc, '-std=c11','-D_POSIX_C_SOURCE=200809L','-Wall','-Wextra','-Werror','-I',str(tmp),'-I',str(MAIN),'-I',str(PORT/'include'),'-I',str(PORT/'upstream/main'),'-I',str(cj),str(tmp/'test.c'),str(PORT/'provider.c'),str(cj/'cJSON.c'),'-o',str(tmp/'test')], check=True)
        subprocess.run([str(tmp/'test')], check=True, timeout=15)

if __name__ == '__main__': main()
