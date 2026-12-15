#!/usr/bin/env python3
"""Exercise the production SSE and DR01 voice transports with synthetic ESP-TLS and time.

The Opus encoder is stubbed: this harness pins the wire contract (framed Opus
uplink, ownership of complete DR01 PCM clips, tool continuation, bounds and
failure handling), not the codec itself. The real encoder is only exercised on target.
"""
import argparse
import base64
import json
import os
import runpy
from pathlib import Path
import shlex
import subprocess
import tempfile

MAIN = Path(__file__).resolve().parents[1] / 'project/main'
PORT = MAIN.parent / 'components/duck_agent_port/include'
HEADERS = {
    'esp_err.h': '#pragma once\ntypedef int esp_err_t;\n',
    'esp_crt_bundle.h': 'int esp_crt_bundle_attach(void *);',
    'esp_log.h': '#define ESP_LOGW(tag, ...) do { } while (0)',
    'esp_heap_caps.h': '#include <stddef.h>\n#define MALLOC_CAP_SPIRAM 1\n#define MALLOC_CAP_8BIT 2\nvoid *heap_caps_malloc(size_t,int);\nvoid *heap_caps_calloc(size_t,size_t,int);',
    'esp_random.h': '#include <stddef.h>\nvoid esp_fill_random(void *,size_t);',
    'esp_timer.h': '#include <stdint.h>\nint64_t esp_timer_get_time(void);',
    'freertos/FreeRTOS.h': '#define pdMS_TO_TICKS(ms) (ms)',
    'freertos/task.h': 'void vTaskDelay(unsigned);',
    'esp_tls.h': '''#include <stdbool.h>
#include <sys/types.h>
#define ESP_TLS_ERR_SSL_WANT_READ (-1)
#define ESP_TLS_ERR_SSL_WANT_WRITE (-2)
typedef struct esp_tls esp_tls_t;
typedef struct {bool non_block;int timeout_ms;const unsigned char *cacert_buf;size_t cacert_bytes;} esp_tls_cfg_t;
esp_tls_t *esp_tls_init(void);
int esp_tls_conn_new_async(const char *,int,int,const esp_tls_cfg_t *,esp_tls_t *);
ssize_t esp_tls_conn_write(esp_tls_t *,const void *,size_t);
ssize_t esp_tls_conn_read(esp_tls_t *,void *,size_t);
int esp_tls_conn_destroy(esp_tls_t *);
''',
}
HARNESS = r'''
#include <assert.h>
#include <stdlib.h>
static void tracked_free(void *p);
#define free tracked_free
#include "direct_responses_voice.c"
#include "provider.c"
#undef free

struct esp_tls {int handshakes;};
const char _binary_isrg_roots_pem_start[]="test roots";
const char _binary_isrg_roots_pem_end[]="";
static struct esp_tls session;
static unsigned connects, destroys, pcm_allocs, pcm_frees, eof_reads;
static bool tls_open, fail_pcm_alloc, fail_result_alloc;
static size_t fail_cache_size;
static int64_t clock_us, cancel_at, delay_headers, delay_encode;
static bool never_close, fail_close, fail_alloc, fail_connect, fail_write, fail_encode;
static size_t tx, rx, nr, fragment, stall_rx_at;
static unsigned read_stalls;
static uint8_t *pcm_alloc;
static size_t pcm_alloc_bytes;
static void tracked_free(void *p){
    if(p && p==pcm_alloc){
        const uint8_t *data=p;
        for(size_t i=0;i<pcm_alloc_bytes;i++)assert(data[i]==0);
        pcm_alloc=NULL;pcm_alloc_bytes=0;pcm_frees++;
    }
    free(p);
}
static uint8_t request[131072], response[20000000];
static FILE *capture;
static char last_key[37];

/* Deterministic Opus stand-in: 67 fixed 90-byte packets for the 4 s capture. */
size_t duck_opus_encode_turn(const int16_t *pcm,size_t samples,uint8_t *out,size_t cap){
    assert(pcm && !direct_voice_waiting_for_reply());
    clock_us+=delay_encode;
    if(fail_encode)return 0;
    const size_t frames=(samples+DUCK_OPUS_FRAME_SAMPLES-1u)/DUCK_OPUS_FRAME_SAMPLES;
    const size_t need=frames*(2u+90u);
    if(need>cap)return 0;
    size_t n=0;
    for(size_t f=0;f<frames;f++){
        out[n++]=(uint8_t)(90u>>8);out[n++]=(uint8_t)90u;
        for(size_t i=0;i<90;i++)out[n++]=(uint8_t)(f*31u+i);
    }
    return n;
}

int64_t esp_timer_get_time(void){return clock_us;}
void vTaskDelay(unsigned ticks){clock_us+=(int64_t)ticks*1000;}
static bool active(int64_t until){return clock_us<until && (!cancel_at || clock_us<cancel_at);}
int esp_crt_bundle_attach(void *x){(void)x;return 0;}
void esp_fill_random(void *p,size_t n){static uint8_t seed=0;assert(n==16);memset(p,++seed,n);}
bool duck_port_text_valid(const char *s,size_t n,bool multi){(void)multi;return s && *s && strlen(s)<=n;}
void *heap_caps_malloc(size_t size,int cap){
    assert(cap==3);
    if(fail_cache_size && size==fail_cache_size)return NULL;
    if(size==sizeof(duck_voice_result_t)){
#ifdef FLASHDUCK_VOICE_DR01
        assert(!tls_open && pcm_alloc);
#endif
        if(fail_result_alloc)return NULL;
    }
    return fail_alloc?NULL:malloc(size);
}
void *heap_caps_calloc(size_t n,size_t size,int cap){
    assert(cap==3 && n==1 && size>0 && !pcm_alloc && tls_open && direct_voice_waiting_for_reply());
    if(fail_pcm_alloc)return NULL;
    pcm_alloc=calloc(n,size);assert(pcm_alloc);pcm_alloc_bytes=size;pcm_allocs++;
    return pcm_alloc;
}
esp_tls_t *esp_tls_init(void){assert(!tls_open);tls_open=true;session.handshakes=0;return &session;}
int esp_tls_conn_new_async(const char *host,int len,int port,const esp_tls_cfg_t *cfg,esp_tls_t *tls){
    assert(tls==&session && tls_open && len==(int)strlen(host) && !strcmp(host,"pie.meetlife.com.cn") && port==443);
    assert(cfg->non_block && cfg->timeout_ms==1800 && cfg->cacert_buf && cfg->cacert_bytes>0);
    if(!session.handshakes++) {connects++;return fail_connect?-3:0;}
    assert(session.handshakes==2);return 1;
}
ssize_t esp_tls_conn_write(esp_tls_t *tls,const void *bytes,size_t n){
    static bool wait;assert(tls==&session && tls_open && n && n<=2048 && !direct_voice_waiting_for_reply());
    if(fail_write)return -3;
    if(wait=!wait,wait)return ESP_TLS_ERR_SSL_WANT_WRITE;
    if(n>2039)n=2039;
    assert(tx+n<sizeof(request));memcpy(request+tx,bytes,n);tx+=n;return (ssize_t)n;
}
ssize_t esp_tls_conn_read(esp_tls_t *tls,void *dst,size_t n){
    assert(tls==&session && tls_open && n && direct_voice_waiting_for_reply());
    if(clock_us<delay_headers) return ESP_TLS_ERR_SSL_WANT_READ;
    if(rx==nr){eof_reads++;return never_close?ESP_TLS_ERR_SSL_WANT_READ:fail_close?-3:0;}
    if(n>nr-rx)n=nr-rx;
    if(n>fragment)n=fragment;
    if(stall_rx_at && read_stalls){
        if(rx==stall_rx_at){read_stalls--;return ESP_TLS_ERR_SSL_WANT_READ;}
        if(rx<stall_rx_at && n>stall_rx_at-rx)n=stall_rx_at-rx;
    }
    memcpy(dst,response+rx,n);rx+=n;return (ssize_t)n;
}
int esp_tls_conn_destroy(esp_tls_t *tls){
    assert(tls==&session && tls_open && !direct_voice_waiting_for_reply());
    tls_open=false;destroys++;return 0;
}

#define TYPE "Content-Type: application/octet-stream\r\n"
static void headers(int code,const char *type,const char *extra,size_t len){
    char length[64];
    snprintf(length,sizeof(length),"Content-Length: %zu\r\n",len);
    int n=snprintf((char *)response,sizeof(response),"HTTP/1.1 %d Result\r\n%s%s%s%s\r\n",code,
        type?type:"",length,extra?extra:"","Connection: close\r\n");
    assert(n>0);nr=(size_t)n;
}
static void put32(uint8_t *p,size_t v){p[0]=(uint8_t)(v>>24);p[1]=(uint8_t)(v>>16);p[2]=(uint8_t)(v>>8);p[3]=(uint8_t)v;}
static size_t frame_body(uint8_t *out,const char *json,const char *user,const char *token,size_t pcm){
    const size_t jl=strlen(json),ul=user?strlen(user):0,cl=token?strlen(token):0;
    memcpy(out,"DR01",4);put32(out+4,jl);put32(out+8,ul);put32(out+12,cl);put32(out+16,pcm);
    size_t n=20;memcpy(out+n,json,jl);n+=jl;
    if(ul){memcpy(out+n,user,ul);n+=ul;}
    if(cl){memcpy(out+n,token,cl);n+=cl;}
    for(size_t i=0;i<pcm;i++)out[n++]=(uint8_t)(i*7u+3u);
    return n;
}
static void frame(const char *json,const char *user,const char *token,size_t pcm){
    static uint8_t body[1300000];
    const size_t n=frame_body(body,json,user,token,pcm);
    headers(200,TYPE,NULL,n);
    memcpy(response+nr,body,n);nr+=n;
}

#define DONE "{\"status\":\"completed\",\"output\":"
#define REASON "{\"type\":\"reasoning\",\"encrypted_content\":\"opaque\",\"summary\":[]}"
#define MSG "{\"type\":\"message\",\"role\":\"assistant\",\"content\":[{\"type\":\"output_text\",\"text\":\"before tool\"}]}"
#define TOOL(id) "{\"type\":\"function_call\",\"id\":\"fc_" id "\",\"call_id\":\"" id "\",\"name\":\"device_status\",\"arguments\":\"{}\"}"
static const char tool1[]=DONE "[" REASON "," MSG "," TOOL("call_a") "]}";
static const char tool2[]=DONE "[" TOOL("call_b") "]}";
static const char tool3[]=DONE "[" TOOL("call_c") "]}";
static const char final[]=DONE "[{\"type\":\"message\",\"role\":\"assistant\",\"content\":[{\"type\":\"output_text\",\"text\":\"hello\"}]}]}";
#define BOARD_KEY "fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210"
static const char cont[]="0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
static const char spec[]="[{\"name\":\"device_status\",\"description\":\"fixture\",\"input_schema\":{\"type\":\"object\",\"properties\":{},\"additionalProperties\":false}}]";
static const char result[]="{\"mode\":\"ai\",\"agent\":\"DuckClaw\",\"motion\":false,\"uptime_s\":0}";
static const char transcript[]="user via ASR\nsecond line";
enum { DIRECT_REPLY = 3, UPSTREAM_INCOMPLETE, FRESH_REPLY };
static unsigned scenario, steps, tools;
static const char *history="[]";
esp_err_t duck_port_voice_history(char *s,size_t n){assert(strlen(history)<n);strcpy(s,history);return ESP_OK;}
esp_err_t context_build_system_prompt(char *s,size_t n){assert(n>=7);strcpy(s,"prompt");return ESP_OK;}
const char *tool_registry_get_tools_json(void){return spec;}
esp_err_t tool_registry_execute(const char *name,const char *args,char *out,size_t n){
    assert(!strcmp(name,"device_status") && !strcmp(args,"{}") && n>=sizeof(result));strcpy(out,result);tools++;return ESP_OK;
}
static void good(void){frame(final,transcript,NULL,6144);}
static void expect_clip(const duck_voice_clip_t *clip,size_t bytes){
    assert(!tls_open && !direct_voice_waiting_for_reply());
    assert(clip->bytes==bytes && pcm_alloc_bytes==bytes && clip->data==pcm_alloc);
    if(bytes){
        assert(clip->data);
        for(size_t i=0;i<bytes;i++)assert(clip->data[i]==(uint8_t)(i*7u+3u));
    }else assert(!clip->data);
}
static uint8_t *new_wav(void){
    uint8_t *p=malloc(DUCK_ASR_WAV_SIZE);assert(p);
    duck_asr_wav_header(p);for(size_t i=44;i<DUCK_ASR_WAV_SIZE;i++)p[i]=(uint8_t)i;
    return p;
}
static void validate_request(void){
    char *packet=(char *)request;request[tx]=0;
    static const char path[]="POST /model-request/v1/responses HTTP/1.1\r\n";
    assert(!strncmp(packet,path,sizeof(path)-1));
    assert(strstr(packet,"\r\nHost: pie.meetlife.com.cn\r\n") && strstr(packet,"\r\nConnection: close\r\n"));
    assert(strstr(packet,"\r\nAuthorization: FlashDuck " BOARD_KEY "\r\n"));
    char *key=strstr(packet,"Idempotency-Key: ");assert(key);key+=17;
    for(size_t i=0;i<36;i++)assert(i==8||i==13||i==18||i==23?key[i]=='-':strchr("0123456789abcdef",key[i])!=NULL);
    assert(key[14]=='4' && strchr("89ab",key[19]) && !strncmp(key+36,"\r\n",2) && memcmp(key,last_key,36));
    memcpy(last_key,key,36);
    /* Pin the server's DR01 contract independently of the firmware macro. */
    const char accept[]="\r\nAccept: application/octet-stream\r\n";
    char *end=strstr(packet,"\r\n\r\n");assert(end);
    const char *accept_line=strstr(packet,accept);
    assert(accept_line && accept_line<end && strstr(packet,"\r\nContent-Type: application/json\r\n"));
    unsigned accepts=0;
    for(const char *line=strstr(packet,"\r\n");line && line<end;line=strstr(line+2,"\r\n")){
        if(!strncasecmp(line+2,"Accept:",7))accepts++;
    }
    assert(accepts==1);
    char *body=end+4;
    const char *len=strstr(packet,"Content-Length: ");assert(len && strtoul(len+16,NULL,10)==tx-(size_t)(body-packet));
    assert(!strstr(body,BOARD_KEY) && !strstr(packet,"X-User-Id:") && !strstr(packet,"Bearer "));
    fprintf(capture,"%s\n",body);
}
static int exchange(const char *token,const char *body,const char *next,uint8_t **wav,bool (*fn)(int64_t),int64_t deadline,duck_voice_step_t *step,duck_voice_metadata_t check,void *context){
    unsigned i=steps++;assert(i<3 && (i==0)==(next==NULL));
    assert(!strcmp(token,BOARD_KEY) && deadline==DUCK_VOICE_TURN_BUDGET_US);
    if(i==0 && scenario==UPSTREAM_INCOMPLETE){
        const char error[]="{\"code\":\"voice_model_failed\"}";
        headers(502,"Content-Type: application/json\r\n",NULL,sizeof(error)-1);
        memcpy(response+nr,error,sizeof(error)-1);nr+=sizeof(error)-1;
    }else if(i==0 && (scenario==DIRECT_REPLY || scenario==FRESH_REPLY))good();
    else if(i==0)frame(tool1,transcript,scenario==2?NULL:cont,0);
    else if(i==1)frame(tool2,NULL,cont,0);
    else frame(scenario==1?tool3:final,NULL,scenario==1?cont:NULL,scenario==1?0:6144);
    tx=rx=0;
    unsigned closed=destroys, allocated=pcm_allocs;
    int code=direct_voice_exchange(token,body,next,wav,fn,deadline,step,check,context);
    assert(destroys==closed+1);
    bool playable=code==200 && !step->continuation[0];
    expect_clip(&step->clip,playable?6144:0);
    assert(pcm_allocs==allocated+playable);
    validate_request();return code;
}
static bool checked(void *unused,const char *json,const duck_voice_step_t *step){
    (void)unused;
    assert(tls_open && direct_voice_waiting_for_reply() && !step->clip.data && !step->clip.bytes);
    return !strcmp(json,final);
}
static void transport_clip(int expected,bool sent,size_t bytes){
    uint8_t *wav=new_wav();duck_voice_step_t step={0};unsigned before=connects,ended=destroys;
    tx=rx=0;clock_us=0;eof_reads=0;
    assert(direct_voice_exchange(BOARD_KEY,"{\"audio_model\":\"x\"}",NULL,&wav,active,DUCK_VOICE_TURN_BUDGET_US,&step,checked,NULL)==expected);
    assert(connects==before+1 && destroys==ended+1 && (wav==NULL)==sent);
    expect_clip(&step.clip,bytes);
    if(expected==200)assert(!eof_reads && !strcmp(step.transcript,transcript));
    else assert(!step.transcript[0] && !step.continuation[0]);
    unsigned freed=pcm_frees;
    duck_voice_step_clear(&step);free(wav);
    expect_clip(&step.clip,0);
    assert(pcm_frees==freed+(bytes!=0));
}
static void transport(int expected,bool sent){transport_clip(expected,sent,expected==200?6144:0);}
/* Encoding happens before connecting so Content-Length is exact; these paths
   destroy the TLS object even though no TLS handshake was attempted. */
static void transport_no_connect(int expected,bool sent){
    uint8_t *wav=new_wav();duck_voice_step_t step={0};unsigned before=connects,ended=destroys;
    tx=rx=0;clock_us=0;
    assert(direct_voice_exchange(BOARD_KEY,"{\"audio_model\":\"x\"}",NULL,&wav,active,DUCK_VOICE_TURN_BUDGET_US,&step,checked,NULL)==expected);
    assert(connects==before && destroys==ended+1 && (wav==NULL)==sent);
    expect_clip(&step.clip,0);
    duck_voice_step_clear(&step);free(wav);
}
static void wire_limit(bool initial){
    const size_t max=initial?DUCK_RESPONSES_REQUEST_MAX:DUCK_VOICE_REQUEST_MAX;
    const size_t audio=initial?4u*((67u*92u+2u)/3u):DUCK_VOICE_CONT_LEN;
    const size_t field=initial?sizeof(",\"audio\":\"")-1:sizeof(",\"audio_continuation\":\"")-1;
    /* json_len = (base_len-1) + field + audio + 2, so this base fills the cap. */
    const size_t base_len=max-field-audio-2u+1u;
    char *base=malloc(base_len+2);assert(base);
    memset(base,'x',base_len+1);memcpy(base,"{\"k\":\"",6);
    base[base_len-1]='"';base[base_len]='}';base[base_len+1]=0;
    uint8_t *wav=initial?new_wav():NULL;duck_voice_step_t step={0};
    unsigned before=connects;tx=rx=0;clock_us=0;
    assert(direct_voice_exchange(BOARD_KEY,base,initial?NULL:cont,&wav,active,DUCK_VOICE_TURN_BUDGET_US,&step,checked,NULL)==0);
    assert(connects==before && !tx && (wav!=NULL)==initial);
    expect_clip(&step.clip,0);
    base[base_len-2]='"';base[base_len-1]='}';base[base_len]=0;
    good();
    assert(direct_voice_exchange(BOARD_KEY,base,initial?NULL:cont,&wav,active,DUCK_VOICE_TURN_BUDGET_US,&step,checked,NULL)==200);
    assert(connects==before+1 && !wav);
    expect_clip(&step.clip,6144);
    request[tx]=0;char *body=strstr((char *)request,"\r\n\r\n");assert(body);body+=4;
    assert(strlen(body)==max);
    duck_voice_step_clear(&step);free(base);
}
int dr01_main(int argc,char **argv){
    assert(argc==2);capture=fopen(argv[1],"w");assert(capture);
    static const duck_ai_config_t config={.board_key_hex=BOARD_KEY};duck_port_llm_configure(&config);
    fragment=1;
    for(scenario=0;scenario<4;scenario++){
        if(scenario==1){
            history="[{\"role\":\"user\",\"content\":\"older\"},{\"role\":\"assistant\",\"content\":\"reply\"}]";
        }
        steps=tools=0;clock_us=0;uint8_t *wav=new_wav();duck_voice_result_t *out=NULL;
        int status=duck_port_voice_run(&wav,active,exchange,&out);
        assert(!wav && (status==200)==(out!=NULL));
        if(scenario>=2)assert(steps==1 && tools==0);else assert(steps==3 && tools==2);
        if(scenario==1 || scenario==2)assert(!out && status==0);
        else{
            assert(out && !strcmp(out->text.user,transcript) && !strcmp(out->text.assistant,"hello"));
            expect_clip(&out->clip,6144);
        }
        unsigned freed=pcm_frees;
        duck_voice_result_free(out);
        assert(!pcm_alloc && pcm_frees==freed+(status==200));
    }
    /* A potentially billed 502 is terminal: no tool, PCM, or retry. A new
       capture is independent and validate_request checks the fresh UUID. */
    for(scenario=UPSTREAM_INCOMPLETE;scenario<=FRESH_REPLY;scenario++){
        steps=tools=0;clock_us=0;
        const unsigned opened=connects, closed=destroys;
        const bool success=scenario==FRESH_REPLY;
        uint8_t *wav=new_wav();duck_voice_result_t *out=NULL;
        assert(duck_port_voice_run(&wav,active,exchange,&out)==(success?200:502));
        assert(!wav && steps==1 && !tools && connects==opened+1 && destroys==closed+1);
        if(success){
            assert(out && !strcmp(out->text.user,transcript) && !strcmp(out->text.assistant,"hello"));
            expect_clip(&out->clip,6144);
        }else assert(!out && !pcm_alloc);
        duck_voice_result_free(out);
    }
    /* If the provider cannot allocate the result, it still wipes and releases
       the completed clip acquired from transport. */
    scenario=DIRECT_REPLY;steps=tools=0;clock_us=0;fail_result_alloc=true;
    unsigned freed=pcm_frees;
    uint8_t *losing_wav=new_wav();duck_voice_result_t *lost=NULL;
    assert(duck_port_voice_run(&losing_wav,active,exchange,&lost)==0);
    assert(!losing_wav && !lost && !pcm_alloc && pcm_frees==freed+1 && steps==1 && !tools);
    fail_result_alloc=false;
    fclose(capture);
    fragment=1024;
    unsigned before=connects;uint8_t *wav=new_wav();duck_voice_step_t step={0};
    assert(direct_voice_exchange("legacy.jwt.token","{\"audio_model\":\"x\"}",NULL,&wav,active,DUCK_VOICE_TURN_BUDGET_US,&step,checked,NULL)==0);
    assert(connects==before && wav);free(wav);
    const int auth_errors[]={401,403,503};
    for(size_t i=0;i<sizeof(auth_errors)/sizeof(*auth_errors);i++){
        headers(auth_errors[i],"Content-Type: application/json\r\n",NULL,0);
        transport(auth_errors[i],true);
    }
    good();transport(200,true);
    /* Reject model metadata before allocating the reply. */
    unsigned allocated=pcm_allocs;
    frame("{}",transcript,NULL,6144);transport(0,true);
    assert(pcm_allocs==allocated);
    good();fail_pcm_alloc=true;transport(0,true);fail_pcm_alloc=false;
    assert(pcm_allocs==allocated);
    for(int s=300;s<600;s+=29){headers(s,TYPE,NULL,0);transport(s,true);}
    const char *extra[]={"Transfer-Encoding: chunked\r\n","Content-Encoding: identity\r\n"," Content-Length: 26\r\n","Content-Length : 26\r\n","X-Bad: ab\001cd\r\n"};
    for(size_t i=0;i<sizeof(extra)/sizeof(*extra);i++){frame(final,transcript,NULL,6144);
        char *hdr=(char *)response;char *insert=strstr(hdr,"Connection: close\r\n");assert(insert);
        memmove(insert+strlen(extra[i]),insert,strlen(insert)+1);memcpy(insert,extra[i],strlen(extra[i]));nr+=strlen(extra[i]);
        transport(0,true);}
    frame(final,transcript,NULL,6144);((char *)response)[9]='9';transport(0,true);
    headers(200,TYPE,NULL,0);transport(0,true);
    headers(200,NULL,NULL,0);transport(0,true);
    /* Declared length disagrees with the frame's own segment lengths. */
    frame(final,transcript,NULL,6144);
    {char *len=strstr((char *)response,"Content-Length: ");assert(len);
     snprintf(len,32,"Content-Length: %zu\r\n",nr-1);}
    transport(0,true);
    /* Frame header rejections. */
    const struct {int magic,odd,no_pcm,both,short_cont,mismatch;} bad[]={{1,0,0,0,0,0},{0,1,0,0,0,0},{0,0,1,0,0,0},{0,0,0,1,0,0},{0,0,0,0,1,0},{0,0,0,0,0,1}};
    for(size_t i=0;i<sizeof(bad)/sizeof(*bad);i++){
        uint8_t *hdr=response;static uint8_t body[1300000];
        size_t pcm=bad[i].odd?6145:bad[i].no_pcm?0:6144;
        const char *token=bad[i].both||bad[i].short_cont?cont:NULL;
        size_t n=frame_body(body,final,transcript,bad[i].short_cont?"0123456789abcdef":token,pcm);
        if(bad[i].both){n=frame_body(body,final,transcript,cont,6144);}
        if(bad[i].mismatch)n-=2;
        headers(200,TYPE,NULL,bad[i].mismatch?n+2:n);
        memcpy(response+nr,body,n);nr+=n;
        if(bad[i].magic)hdr[nr-n]='X';
        transport(0,true);
    }
    /* Truncated body, trailing bytes and stalled reads. */
    freed=pcm_frees;
    good();nr-=100;transport(0,true);
    assert(pcm_frees==++freed);
    good();response[nr++]='!';transport(0,true);
    assert(pcm_frees==++freed);
    /* Cancel after receiving some of the PCM but before the remainder. */
    good();stall_rx_at=nr-4096;read_stalls=1000;cancel_at=1000000;
    transport(0,true);
    assert(pcm_frees==++freed && !pcm_alloc && rx==stall_rx_at && clock_us>=cancel_at);
    stall_rx_at=0;read_stalls=0;cancel_at=0;
    /* Content-Length is authoritative: no EOF is needed once the frame ends. */
    good();fail_close=true;transport(200,true);fail_close=false;
    good();never_close=true;transport(200,true);never_close=false;
    good();delay_headers=76000000;transport(200,true);assert(clock_us>=76000000);
    delay_headers=92000000;transport(0,true);assert(clock_us<92000000);delay_headers=0;
    good();cancel_at=5000000;delay_headers=90000000;transport(0,true);
    assert(clock_us<5100000);cancel_at=0;delay_headers=0;
    /* The capture buffer is only released once the request body is written. */
    good();fail_alloc=true;transport_no_connect(0,false);fail_alloc=false;
    good();fail_encode=true;transport_no_connect(0,false);fail_encode=false;
    good();cancel_at=5000000;delay_encode=6000000;transport_no_connect(0,false);
    cancel_at=0;delay_encode=0;
    good();fail_write=true;transport(0,false);fail_write=false;
    good();fail_connect=true;transport(0,false);fail_connect=false;
    /* PCM cap and a whole max-size utterance. */
    assert(DUCK_DR01_PCM_MAX==1152000u);
    frame(final,transcript,NULL,DUCK_DR01_PCM_MAX);transport_clip(200,true,DUCK_DR01_PCM_MAX);
    frame(final,transcript,NULL,DUCK_DR01_PCM_MAX+2);transport(0,true);
    wire_limit(true);wire_limit(false);
    assert(pcm_allocs==pcm_frees && !pcm_alloc && !tls_open);
    return 0;
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cjson', type=Path, default=MAIN.parent/'managed_components/espressif__cjson')
    parser.add_argument('--capture', type=Path, help='export synthetic firmware requests as JSON Lines')
    opts = parser.parse_args()
    cj = opts.cjson.resolve()
    if not (cj/'cJSON.c').is_file(): cj = cj/'cJSON'
    directory = PORT.parent
    provider = runpy.run_path(str(directory/'test-provider.py'))
    with tempfile.TemporaryDirectory(prefix='duck-voice-dr01-test-') as root:
        tmp = Path(root)
        for name, content in {**HEADERS, **provider['HEADERS']}.items():
            path = tmp/name
            path.parent.mkdir(parents=True, exist_ok=True)
            if name == 'esp_heap_caps.h': content = HEADERS[name]
            path.write_text(content)
        (tmp/'test.c').write_text(HARNESS + '\n#ifdef FLASHDUCK_VOICE_DR01\nint main(int argc,char **argv){return dr01_main(argc,argv);}\n#else\n' + (MAIN.parents[1]/'tests/voice-sse-host.c').read_text() + '\n#endif\n')
        binary = tmp/'test'
        cap = opts.capture or tmp/'requests.jsonl'
        flags = ['-Wl,-dead_strip'] if os.uname().sysname == 'Darwin' else ['-Wl,--gc-sections']
        compile_cmd = [*shlex.split(os.environ.get('CC','cc')), '-std=c11', '-D_POSIX_C_SOURCE=200809L',
                        '-Wall', '-Wextra', '-Werror', '-ffunction-sections', '-fdata-sections', *flags,
                        '-I', str(tmp), '-I', str(MAIN), '-I', str(PORT), '-I', str(directory),
                        '-I', str(directory/'upstream/main'), '-I', str(cj), str(tmp/'test.c'), str(cj/'cJSON.c'),
                        '-o', str(binary)]
        subprocess.run([*compile_cmd, '-DFLASHDUCK_VOICE_DR01=1'], check=True)
        subprocess.run([str(binary),str(cap)], check=True, timeout=30)
        requests = [json.loads(line) for line in cap.read_text().splitlines()]
        subprocess.run([*compile_cmd, str(MAIN/'direct_voice_sse.c'), str(MAIN/'direct_tts_stream.c')], check=True)
        subprocess.run([str(binary)], check=True, timeout=30)
    assert len(requests) == 11
    common = {'instructions': 'prompt', 'stream': False, 'store': False,
              'max_output_tokens': 384, 'parallel_tool_calls': False, 'include': ['reasoning.encrypted_content'],
              'tools': [{'type': 'function', 'name': 'device_status', 'description': 'fixture',
                         'parameters': {'type': 'object', 'properties': {}, 'additionalProperties': False}}]}
    history = [{'role': 'user', 'content': 'older'}, {'role': 'assistant', 'content': 'reply'}]
    user = [{'role': 'user', 'content': 'user via ASR\nsecond line'}]
    reason = {'type': 'reasoning', 'encrypted_content': 'opaque', 'summary': []}
    message = {'type': 'message', 'role': 'assistant', 'content': [{'type': 'output_text', 'text': 'before tool'}]}
    def replay(name):
        return [{'type': 'function_call', 'id': 'fc_call_' + name, 'call_id': 'call_' + name, 'name': 'device_status', 'arguments': '{}'},
                {'type': 'function_call_output', 'call_id': 'call_' + name, 'output': '{"mode":"ai","agent":"DuckClaw","motion":false,"uptime_s":0}'}]
    for start, count, hist in [(0, 3, []), (3, 3, history), *((i, 1, history) for i in range(6, 11))]:
        for step, req in enumerate(requests[start:start+count]):
            assert 'model' not in req
            assert {k: v for k, v in req.items() if k not in ('input', 'audio', 'audio_continuation', 'audio_format')} == dict(common, audio_model='duck')
            if step == 0:
                assert req['input'] == hist and 'audio_continuation' not in req
                assert req['audio_format'] == 'opus'
                frames = base64.b64decode(req['audio'], validate=True)
                packets, pos = 0, 0
                while pos < len(frames):
                    n = int.from_bytes(frames[pos:pos+2], 'big')
                    assert n == 90 and pos + 2 + n <= len(frames)
                    pos += 2 + n
                    packets += 1
                assert packets == 67 and pos == len(frames)
            else:
                assert 'audio_format' not in req and 'audio' not in req
                assert req['audio_continuation'] == '0123456789abcdef' * 4
                assert req['input'] == hist + user + [reason, message] + replay('a') + (replay('b') if step == 2 else [])
    print('PASS: DR01 voice transport, framed Opus uplink, duck marker, exact WAV-free request caps, three-step tool loop, TLS closure, complete owned PCM, failure cleanup and max clip')


if __name__ == '__main__':
    main()
