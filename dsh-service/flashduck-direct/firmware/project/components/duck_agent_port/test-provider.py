#!/usr/bin/env python3
"""Use the real Responses adapter + cJSON with fixture transport and RNG only.

No credentials, network, ESP32 or paid inference. The separate core regression
uses the production text validator and actual pinned DuckClaw message bus/loop.
"""
import argparse
import os
import shlex
import subprocess
import tempfile
from pathlib import Path

PORT = Path(__file__).resolve().parent
HEADERS = {
    'esp_err.h': '#pragma once\ntypedef int esp_err_t; enum {ESP_OK,ESP_FAIL,ESP_ERR_INVALID_SIZE,ESP_ERR_NO_MEM,ESP_ERR_INVALID_RESPONSE,ESP_ERR_INVALID_ARG,ESP_ERR_TIMEOUT,ESP_ERR_INVALID_STATE,ESP_ERR_NOT_SUPPORTED};',
    'esp_random.h': '#include <stddef.h>\nvoid esp_fill_random(void *, size_t);',
    'esp_crt_bundle.h': 'int esp_crt_bundle_attach(void *);',
    'esp_timer.h': '#include <stdint.h>\nint64_t esp_timer_get_time(void);',
    'esp_heap_caps.h': '#include <stdlib.h>\n#define MALLOC_CAP_SPIRAM 1\n#define MALLOC_CAP_8BIT 2\n#define heap_caps_malloc(n,f) malloc(n)',
    'esp_http_client.h': '''#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
typedef void *esp_http_client_handle_t;
typedef struct {int event_id; void *user_data; char *header_key, *header_value;} esp_http_client_event_t;
typedef struct {const char *url; int method,timeout_ms; bool disable_auto_redirect; int max_authorization_retries,transport_type; int (*crt_bundle_attach)(void*); int buffer_size,buffer_size_tx; esp_err_t (*event_handler)(esp_http_client_event_t*); void *user_data;} esp_http_client_config_t;
#define HTTP_METHOD_POST 1
#define HTTP_TRANSPORT_OVER_SSL 2
#define HTTP_EVENT_ON_HEADER 3
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t*);
esp_err_t esp_http_client_set_header(esp_http_client_handle_t,const char*,const char*);
esp_err_t esp_http_client_open(esp_http_client_handle_t,int);
int esp_http_client_write(esp_http_client_handle_t,const char*,int);
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t);
int esp_http_client_get_status_code(esp_http_client_handle_t);
int esp_http_client_read(esp_http_client_handle_t,char*,int);
bool esp_http_client_is_complete_data_received(esp_http_client_handle_t);
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t);''',
}
HARNESS = r'''
#include "provider.c"
#include <assert.h>
static duck_ai_config_t owner;
static char *mime="application/json; charset=utf-8";
static const char *reply;
static char wire[REQUEST_CAP+1], keys[100][37];
static int requests,opened,cleaned,status=200,used,written,headers,body_len,tx_size,fail_at;
static bool complete=true, dup_mime=false, chunked=false;
static esp_http_client_config_t conf;
static const char spec[]="[{\"name\":\"device_status\",\"description\":\"Status\",\"input_schema\":{\"type\":\"object\",\"properties\":{},\"additionalProperties\":false}}]";
#define DONE "\"object\":\"response\",\"status\":\"completed\",\"output\":"
#define MSG "{\"type\":\"message\",\"role\":\"assistant\",\"status\":\"completed\",\"content\":[{\"type\":\"output_text\",\"text\":\"你\"},{\"type\":\"output_text\",\"text\":\"好\"}]}"
#define REASON "{\"type\":\"reasoning\",\"id\":\"rs_123\",\"summary\":[],\"encrypted_content\":\"ciphertext\"}"
#define TOOL "{\"type\":\"function_call\",\"id\":\"fc_not_call_id\",\"call_id\":\"call_123\",\"name\":\"device_status\",\"arguments\":\"{}\",\"status\":\"completed\"}"
static const char text_reply[]="{" DONE "[" MSG "]}";
static const char tool_reply[]="{" DONE "[" REASON "," MSG "," TOOL "]}";
int esp_crt_bundle_attach(void *p){(void)p;return 0;}
int64_t esp_timer_get_time(void){return 0;}
/* Deterministic test hook only. Production uses ESP hardware randomness (STA on). */
void esp_fill_random(void *b,size_t n){static uint8_t seed=1;assert(n==16);memset(b,seed++,n);}
bool duck_port_text_valid(const char *t,size_t n,bool m){(void)m;return t&&*t&&strnlen(t,n+1)<=n;}
esp_err_t duck_port_voice_history(char *b,size_t n){(void)b;(void)n;assert(0);return ESP_FAIL;}
esp_err_t context_build_system_prompt(char *b,size_t n){(void)b;(void)n;assert(0);return ESP_FAIL;}
const char *tool_registry_get_tools_json(void){assert(0);return NULL;}
esp_err_t tool_registry_execute(const char *a,const char *b,char *c,size_t n){(void)a;(void)b;(void)c;(void)n;assert(0);return ESP_FAIL;}
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *c){
 assert(!strcmp(c->url,"https://pie.meetlife.com.cn/model-request/v1/responses"));assert(c->method==HTTP_METHOD_POST && c->disable_auto_redirect && c->max_authorization_retries==-1 && c->transport_type==HTTP_TRANSPORT_OVER_SSL && c->crt_bundle_attach==esp_crt_bundle_attach);conf=*c;tx_size=c->buffer_size_tx;requests++;assert(requests<=99);used=written=headers=body_len=0;wire[0]=0;return (void*)1;
}
esp_err_t esp_http_client_set_header(esp_http_client_handle_t c,const char *k,const char *v){
 (void)c; if(!strcmp(k,"Authorization")){assert(!strncmp(v,"FlashDuck ",10)&&!strcmp(v+10,owner.board_key_hex));assert(tx_size>(int)strlen(v)+32);assert(!(headers&1));headers|=1;}
 else if(!strcmp(k,"Accept")){assert(!strcmp(v,"application/json")&&!(headers&2));headers|=2;}
 else if(!strcmp(k,"Content-Type")){assert(!strcmp(v,"application/json")&&!(headers&4));headers|=4;}
 else if(!strcmp(k,"Idempotency-Key")){assert(strlen(v)==36 && v[14]=='4' && strchr("89ab",v[19]) && !(headers&8));
  for(int i=0;i<36;i++)assert(i==8||i==13||i==18||i==23 ? v[i]=='-' : strchr("0123456789abcdef",v[i])!=NULL);
  for(int i=0;i<requests-1;i++)assert(strcmp(keys[i],v));strcpy(keys[requests-1],v);headers|=8;}
 else assert(!"unexpected header");return ESP_OK;
}
esp_err_t esp_http_client_open(esp_http_client_handle_t c,int n){(void)c;assert(headers==15 && n>0 && (size_t)n<=REQUEST_CAP);body_len=n;opened++;return fail_at==1?ESP_FAIL:ESP_OK;}
int esp_http_client_write(esp_http_client_handle_t c,const char *s,int n){(void)c;if(fail_at==2 && written>0)return -1;int k=n>33?33:n;assert(written+k<=body_len);memcpy(wire+written,s,k);written+=k;wire[written]=0;return k;}
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t c){(void)c;assert(body_len==written);if(fail_at==3)return -1;
 if(mime){esp_http_client_event_t e={.event_id=HTTP_EVENT_ON_HEADER,.user_data=conf.user_data,.header_key="cOnTeNt-TyPe",.header_value=mime};assert(conf.event_handler(&e)==ESP_OK);if(dup_mime)assert(conf.event_handler(&e)==ESP_OK);}return chunked?0:(int64_t)strlen(reply);}
int esp_http_client_get_status_code(esp_http_client_handle_t c){(void)c;return status;}
int esp_http_client_read(esp_http_client_handle_t c,char *p,int max){(void)c;if(fail_at==4)return -1;int k=(int)strlen(reply)-used;if(k>max)k=max;if(k>91)k=91;memcpy(p,reply+used,k);used+=k;return k;}
bool esp_http_client_is_complete_data_received(esp_http_client_handle_t c){(void)c;return complete;}
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t c){(void)c;cleaned++;return ESP_OK;}
static void expect_error(cJSON *msgs,llm_response_t *r){int prev=requests;assert(llm_chat_tools("system",msgs,spec,r)!=ESP_OK && requests==prev+1 && cleaned==requests && !r->tool_use && !r->text && !r->call_count);}
int main(void){
 strcpy(owner.board_key_hex,"fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210");duck_port_llm_configure(&owner);
 cJSON *msgs=cJSON_Parse("[{\"role\":\"user\",\"content\":\"first\"},{\"role\":\"assistant\",\"content\":\"prior\"},{\"role\":\"user\",\"content\":\"now?\"}]");assert(msgs);
 llm_response_t r;reply=tool_reply;assert(llm_chat_tools("system",msgs,spec,&r)==ESP_OK);assert(r.tool_use && r.call_count==1 && eq(r.calls[0].name,"device_status") && eq(r.calls[0].id,"call_123") && eq(r.calls[0].input,"{}"));llm_response_free(&r);
 cJSON *req=parse_json(wire),*in=field(req,"input"),*tool=cJSON_GetArrayItem(field(req,"tools"),0);assert(!strstr(wire,owner.board_key_hex));
 assert(eq(strfield(req,"model"),"duck")&&!field(req,"audio_model")&&eq(strfield(req,"instructions"),"system")&&cJSON_IsFalse(field(req,"stream"))&&cJSON_IsFalse(field(req,"parallel_tool_calls"))&&cJSON_IsFalse(field(req,"store"))&&cJSON_GetNumberValue(field(req,"max_output_tokens"))==384);
 assert(!field(req,"messages")&&!field(req,"previous_response_id") && cJSON_GetArraySize(in)==3 && eq(strfield(cJSON_GetArrayItem(in,1),"content"),"prior"));
 assert(cJSON_GetArraySize(field(req,"tools"))==1 && eq(strfield(tool,"type"),"function")&&eq(strfield(tool,"name"),"device_status")&&cJSON_IsObject(field(tool,"parameters"))&&!field(tool,"function"));cJSON_Delete(req);
 cJSON *use=cJSON_Parse("{\"role\":\"assistant\",\"content\":[{\"type\":\"tool_use\",\"id\":\"call_123\",\"name\":\"device_status\",\"input\":{}}]}");
 cJSON *result=cJSON_Parse("{\"role\":\"user\",\"content\":[{\"type\":\"tool_result\",\"tool_use_id\":\"call_123\",\"content\":\"OK\"}]}");
 cJSON *continued=cJSON_Duplicate(msgs,1);cJSON_AddItemToArray(continued,use);cJSON_AddItemToArray(continued,result);reply=text_reply;chunked=true;
 assert(llm_chat_tools("system",continued,spec,&r)==ESP_OK);assert(!r.tool_use && eq(r.text,"你好") && !r.call_count);llm_response_free(&r);
 assert(requests==2 && opened==2 && cleaned==2 && strcmp(keys[0],keys[1]));req=parse_json(wire);in=field(req,"input");assert(cJSON_GetArraySize(in)==7);
 assert(eq(strfield(req,"model"),"duck")&&!field(req,"audio_model"));
 assert(eq(strfield(cJSON_GetArrayItem(in,3),"type"),"reasoning")&&eq(strfield(cJSON_GetArrayItem(in,3),"encrypted_content"),"ciphertext"));
 assert(eq(strfield(cJSON_GetArrayItem(in,4),"type"),"message"));assert(eq(strfield(cJSON_GetArrayItem(in,5),"id"),"fc_not_call_id"));
 assert(eq(strfield(cJSON_GetArrayItem(in,6),"type"),"function_call_output")&&eq(strfield(cJSON_GetArrayItem(in,6),"call_id"),"call_123")&&eq(strfield(cJSON_GetArrayItem(in,6),"output"),"OK"));cJSON_Delete(req);
 int prev=requests;assert(llm_chat_tools("system",continued,spec,&r)!=ESP_OK&&requests==prev); /* no stale call replay */
 const char *bad[]={"not JSON", "{\"choices\":[{\"message\":{\"content\":\"wrong API\"}}]}","{\"status\":\"incomplete\",\"output\":[" MSG "]}","{\"status\":\"queued\",\"output\":[" MSG "]}","{\"output\":[" MSG "]}","{" DONE "[]}","{" DONE "[" MSG "],\"error\":{}}","{" DONE "[" TOOL "," TOOL "]}","{" DONE "[{\"type\":\"web_search_call\"}]}","{" DONE "[{\"type\":\"reasoning\"}," TOOL "]}","{" DONE "[{\"type\":\"function_call\",\"id\":\"fc1\",\"name\":\"device_status\",\"arguments\":\"{}\"}]}","{" DONE "[{\"type\":\"function_call\",\"call_id\":\"x\",\"name\":\"device_status\",\"arguments\":\"{\\\"angle\\\":30}\"}]}","{" DONE "[{\"type\":\"function_call\",\"call_id\":\"x\",\"name\":\"move\",\"arguments\":\"{}\"}]}","{" DONE "[" MSG "],\"bad\":01}","{" DONE "[" MSG "],\"bad\":\"\\u0000x\"}","{" DONE "[" MSG "],\"bad\":[[],]}","{" DONE "[" MSG "],\"status\":\"completed\"}","{" DONE "[" MSG "]} trailing", "{" DONE "[" MSG "],\"bad\":\"\\uD800\"}"};
 for(size_t i=0;i<sizeof(bad)/sizeof(bad[0]);i++){reply=bad[i];expect_error(msgs,&r);}
 const int statuses[]={302,400,401,403,409,413,429,500,502,503};reply=text_reply;
 for(size_t i=0;i<sizeof(statuses)/sizeof(statuses[0]);i++){status=statuses[i];expect_error(msgs,&r);assert(duck_port_last_status()==status && !used);}
 status=200;prev=requests;
 assert(llm_chat_tools("system",msgs,spec,&r)==ESP_OK && requests==prev+1 && r.text);llm_response_free(&r);
 req=parse_json(wire);assert(eq(strfield(req,"model"),"duck"));cJSON_Delete(req);
 const char *bad_mime[]={NULL,"text/event-stream","text/html","application/jsonp","application/json; charset=latin1"};
 for(size_t i=0;i<sizeof(bad_mime)/sizeof(bad_mime[0]);i++){mime=(char*)bad_mime[i];expect_error(msgs,&r);}
 mime="application/json";dup_mime=true;expect_error(msgs,&r);dup_mime=false;complete=false;expect_error(msgs,&r);complete=true;
 char large[RESPONSE_CAP+2];memset(large,'X',sizeof(large)-1);large[sizeof(large)-1]=0;reply=large;expect_error(msgs,&r);chunked=false;expect_error(msgs,&r);
 reply=text_reply;for(fail_at=1;fail_at<=4;fail_at++)expect_error(msgs,&r);fail_at=0;
 prev=requests;
 const char *bad_keys[]={"", "looks.like.jwt", "bad\r\nheader", "Fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210"};
 for(size_t i=0;i<sizeof(bad_keys)/sizeof(bad_keys[0]);i++){
  strcpy(owner.board_key_hex,bad_keys[i]);assert(llm_chat_tools("system",msgs,spec,&r)!=ESP_OK && requests==prev);
 }
 memset(owner.board_key_hex,'f',sizeof(owner.board_key_hex));assert(llm_chat_tools("system",msgs,spec,&r)!=ESP_OK && requests==prev);
 assert(opened==requests && cleaned==requests);cJSON_Delete(msgs);cJSON_Delete(continued);
 puts("PASS: single fixed PIE Responses URL, FlashDuck board key and unique RFC4122 IDs, fixed duck alias for text and continuation, stateless function_call/output+reasoning continuation, completed JSON output_text, media/sizes/status/conflicts/ambiguous delivery rejected; no fallback, auto-retry or network");
}
'''


def main():
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument('cjson', type=Path)
    cj = args.parse_args().cjson.resolve()
    with tempfile.TemporaryDirectory(prefix='duck-responses-test-') as d:
        root = Path(d)
        for name, data in HEADERS.items():
            (root/name).write_text(data)
        (root/'harness.c').write_text(HARNESS)
        subprocess.run([*shlex.split(os.environ.get('CC', 'cc')), '-std=c11','-D_POSIX_C_SOURCE=200809L', '-Wall','-Wextra','-Werror',
                        '-I',str(root),'-I',str(PORT),'-I',str(PORT/'include'),'-I',str(PORT/'upstream/main'),'-I',str(cj),
                        str(root/'harness.c'),str(cj/'cJSON.c'),'-o',str(root/'provider')],check=True)
        subprocess.run([str(root/'provider')],check=True)


if __name__ == '__main__':
    main()
