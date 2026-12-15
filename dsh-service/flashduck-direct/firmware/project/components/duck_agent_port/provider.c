/* PI user-scoped inference only; the actual DuckClaw loop executes on this board.
 * Exactly one paid POST per invocation. Never switch endpoints, retry an uncertain
 * operation, request a paid credential test, or send a device/internal/provider key. */
#include "duck_voice.h"
#include "duckclaw_config.h"
#include "agent/context_builder.h"
#include "tools/tool_registry.h"
#include "duck_json.h"
#include "llm/llm_proxy.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_random.h"
#include "esp_timer.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define RESPONSE_CAP DUCK_VOICE_JSON_MAX
#define REQUEST_CAP DUCK_RESPONSES_REQUEST_MAX
#define CONTENT_PARTS_MAX 16
static const duck_ai_config_t *cfg;
static atomic_int last_status;
int duck_port_last_status(void) { return atomic_load(&last_status); }

/* Each transport owns its replay state. During tool iterations replay the
 * exact Responses output items (call_id, not id), then function_call_output.
 * Never rely on provider state; discard cache on final answer/error/new turn. */
typedef struct {
    struct { char call_id[sizeof(((llm_tool_call_t *)0)->id)]; char *items; }
        turns[DUCKCLAW_AGENT_MAX_TOOL_ITER];
    size_t count;
} replay_t;
static replay_t local_replay;
static void forget_turns(replay_t *state)
{
    for(size_t i=0;i<state->count;i++) {
        duck_voice_wipe(state->turns[i].items,strlen(state->turns[i].items));
        cJSON_free(state->turns[i].items);
    }
    duck_voice_wipe(state,sizeof(*state));
}
void duck_port_llm_configure(const duck_ai_config_t *c) { forget_turns(&local_replay); cfg=c; }

static cJSON *field(const cJSON *o,const char *k) {return cJSON_GetObjectItemCaseSensitive(o,k);}
static const char *strfield(const cJSON *o,const char *k) {return cJSON_GetStringValue(field(o,k));}
static bool eq(const char *s,const char *expected) {return s && !strcmp(s,expected);}
static bool valid_call_id(const char *id)
{
    size_t n=id?strnlen(id,sizeof(((llm_tool_call_t *)0)->id)):0;
    return n && n<sizeof(((llm_tool_call_t *)0)->id) && strspn(id,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")==n;
}

/* Preflight bounded JSON before recursive cJSON parsing. In particular cJSON
 * permits escaped NUL (C string truncation), deep nesting, unescaped controls
 * and permissive number syntax. Do not let those alter a tool name or reply. */
typedef struct { const unsigned char *p; size_t nodes; } json_cursor;
static void ws(json_cursor *j) {while(*j->p && strchr(" \r\n\t",*j->p)) ++j->p;}
static bool digit(unsigned char c) {return c>='0' && c<='9';}
static int u4(json_cursor *j)
{
    int v=0;
    for(int i=0;i<4;i++) {
        int c=*j->p;
        if(digit((unsigned char)c)) c-='0'; else if(c>='A'&&c<='F') c=c-'A'+10;
        else if(c>='a'&&c<='f') c=c-'a'+10; else return -1;
        ++j->p; v=v*16+c;
    }
    return v;
}
static bool json_string(json_cursor *j)
{
    if (*j->p!='"') return false;
    ++j->p;
    while (*j->p!='"') {
        unsigned c=*j->p;
        if(c<32) return false;
        ++j->p;
        if(c=='\\') {
            unsigned e=*j->p; if(!e)return false; ++j->p;
            if (e=='u') {
                int u=u4(j); if(u<=0 || (u>=0xdc00 && u<=0xdfff))return false;
                if(u>=0xd800 && u<=0xdbff) {
                    if(strncmp((const char*)j->p,"\\u",2))return false;
                    j->p+=2; u=u4(j); if(u<0xdc00 || u>0xdfff)return false;
                }
            } else if(!strchr("\"\\/bfnrt",e)) return false;
        } else if(c>=128) {
            unsigned min; int extra;
            if(c>=0xc2&&c<=0xdf){c&=31;min=0x80;extra=1;}
            else if(c>=0xe0&&c<=0xef){c&=15;min=0x800;extra=2;}
            else if(c>=0xf0&&c<=0xf4){c&=7;min=0x10000;extra=3;} else return false;
            while(extra--){if((*j->p&0xc0)!=0x80)return false;c=(c<<6)|(*j->p++&63);}
            if(c<min || c>0x10ffff || (c>=0xd800&&c<=0xdfff))return false;
        }
    }
    ++j->p; return true;
}
static bool json_value(json_cursor *j,unsigned depth)
{
    if(depth>16 || ++j->nodes>512)return false;
    ws(j); unsigned c=*j->p;
    if(c=='"')return json_string(j);
    if(c=='{' || c=='['){
        unsigned end=c=='{'?'}':']'; ++j->p;ws(j);
        if(*j->p==end){++j->p;return true;}
        for(;;){
            if(c=='{'){if(!json_string(j))return false;ws(j);if(*j->p!=':')return false;++j->p;}
            if(!json_value(j,depth+1))return false;
            ws(j);if(*j->p==end){++j->p;return true;}
            if(*j->p!=',')return false;
            ++j->p;ws(j);
        }
    }
    const char *lit=c=='n'?"null":c=='t'?"true":c=='f'?"false":NULL;
    if(lit){size_t n=strlen(lit);if(strncmp((const char*)j->p,lit,n))return false;j->p+=n;return true;}
    if(c=='-')++j->p;
    if(*j->p=='0')++j->p;else {if(!digit(*j->p))return false;while(digit(*j->p))++j->p;}
    if(*j->p=='.'){++j->p;if(!digit(*j->p))return false;while(digit(*j->p))++j->p;}
    if(*j->p=='e'||*j->p=='E'){++j->p;if(*j->p=='+'||*j->p=='-')++j->p;if(!digit(*j->p))return false;while(digit(*j->p))++j->p;}
    return true;
}
static bool unique_keys(const cJSON *v)
{
    for(const cJSON *c=v->child;c;c=c->next){
        if(cJSON_IsObject(v))for(const cJSON *d=c->next;d;d=d->next)if(!strcmp(c->string,d->string))return false;
        if(c->child && !unique_keys(c))return false;
    }
    return true;
}
static cJSON *parse_json(const char *s)
{
    if(!s)return NULL;
    json_cursor j={(const unsigned char*)s,0};
    if(!json_value(&j,0))return NULL;
    ws(&j);if(*j.p)return NULL;
    cJSON *v=cJSON_ParseWithOpts(s,NULL,true);
    if(v && !unique_keys(v)){cJSON_Delete(v);v=NULL;}
    return v;
}
cJSON *duck_port_parse_json(const char *s)
{
    return parse_json(s);
}
static cJSON *append_object(cJSON *a)
{
    cJSON *o=cJSON_CreateObject();if(!o||!cJSON_AddItemToArray(a,o)){cJSON_Delete(o);return NULL;}return o;
}
static bool input_items(cJSON *out,const cJSON *messages,const replay_t *state,bool initial_audio)
{
    if(!cJSON_IsArray(messages) || (!messages->child && !initial_audio) || cJSON_GetArraySize(messages)>14)return false;
    const char *pending=NULL; size_t used=0; bool tools_started=false;
    const cJSON *m;
    cJSON_ArrayForEach(m,messages){
        const char *role=strfield(m,"role");const cJSON *body=field(m,"content");
        if(!eq(role,"assistant") && !eq(role,"user"))return false;
        if(cJSON_IsString(body)){
            if(tools_started || !duck_port_text_valid(body->valuestring,DUCK_REPLY_MAX,true))return false;
            cJSON *e=append_object(out);
            if(!e || !cJSON_AddStringToObject(e,"role",role) || !cJSON_AddStringToObject(e,"content",body->valuestring))return false;
            continue;
        }
        tools_started=true;
        if(!cJSON_IsArray(body) || cJSON_GetArraySize(body)!=1)return false;
        const cJSON *b=cJSON_GetArrayItem(body,0); const char *type=strfield(b,"type");
        if(eq(role,"assistant") && eq(type,"tool_use")){
            const char *id=strfield(b,"id");const cJSON *args=field(b,"input");
            if(pending || used>=state->count || !eq(id,state->turns[used].call_id) || !eq(strfield(b,"name"),"device_status") ||
               !cJSON_IsObject(args) || args->child)return false;
            cJSON *items=parse_json(state->turns[used++].items);
            if(!cJSON_IsArray(items)){cJSON_Delete(items);return false;}
            while(items->child){cJSON *it=cJSON_DetachItemViaPointer(items,items->child);if(!cJSON_AddItemToArray(out,it)){cJSON_Delete(it);cJSON_Delete(items);return false;}}
            cJSON_Delete(items);pending=id;
        } else if(eq(role,"user") && eq(type,"tool_result")){
            const char *result=strfield(b,"content");
            if(!pending || !eq(strfield(b,"tool_use_id"),pending) || !duck_port_text_valid(result,DUCK_REPLY_MAX,true))return false;
            cJSON *e=append_object(out);
            if(!e || !cJSON_AddStringToObject(e,"type","function_call_output") || !cJSON_AddStringToObject(e,"call_id",pending) || !cJSON_AddStringToObject(e,"output",result))return false;
            pending=NULL;
        } else return false;
    }
    return !pending && used==state->count;
}
static char *request_body(const char *system,const cJSON *messages,const char *spec,const replay_t *state,bool voice,bool initial_audio)
{
    cJSON *root=cJSON_CreateObject(), *tools=parse_json(spec), *out=NULL,*ta=NULL,*tc=NULL,*inc=NULL,*i=NULL;
    const cJSON *tool=cJSON_GetArrayItem(tools,0);const char *desc=strfield(tool,"description");
    const size_t request_cap=voice && !initial_audio ? DUCK_VOICE_REQUEST_MAX : REQUEST_CAP;
    char *body=NULL;
    if(root && cJSON_IsArray(tools) && cJSON_GetArraySize(tools)==1 && eq(strfield(tool,"name"),"device_status") && desc && cJSON_IsObject(field(tool,"input_schema")) &&
       cJSON_AddStringToObject(root,voice?"audio_model":"model","duck") &&
       (!(voice&&initial_audio) || cJSON_AddStringToObject(root,"audio_format","opus")!=NULL) &&
       cJSON_AddStringToObject(root,"instructions",system) && cJSON_AddFalseToObject(root,"stream") && cJSON_AddFalseToObject(root,"store") &&
       cJSON_AddNumberToObject(root,"max_output_tokens",384) && cJSON_AddFalseToObject(root,"parallel_tool_calls") &&
       (out=cJSON_AddArrayToObject(root,"input")) && input_items(out,messages,state,initial_audio) && (ta=cJSON_AddArrayToObject(root,"tools")) && (tc=append_object(ta)) &&
       cJSON_AddStringToObject(tc,"type","function") && cJSON_AddStringToObject(tc,"name","device_status") && cJSON_AddStringToObject(tc,"description",desc) &&
       cJSON_AddItemReferenceToObject(tc,"parameters",field(tool,"input_schema")) && (inc=cJSON_AddArrayToObject(root,"include")) && (i=cJSON_CreateString("reasoning.encrypted_content"))){
        if(cJSON_AddItemToArray(inc,i))body=cJSON_PrintUnformatted(root);else cJSON_Delete(i);
    }
    cJSON_Delete(root);cJSON_Delete(tools);
    if(body && strlen(body)>request_cap){cJSON_free(body);body=NULL;}
    return body;
}
static bool acceptable_item_status(const cJSON *o)
{
    const cJSON *s=field(o,"status");return !s || eq(cJSON_GetStringValue(s),"completed");
}
static bool append_text(char **text,size_t *len,const cJSON *item)
{
    const cJSON *parts=field(item,"content");
    if(!eq(strfield(item,"role"),"assistant") || !cJSON_IsArray(parts) || !parts->child || cJSON_GetArraySize(parts)>CONTENT_PARTS_MAX)return false;
    const cJSON *p;
    cJSON_ArrayForEach(p,parts){
        const char *t=strfield(p,"text");
        if(!eq(strfield(p,"type"),"output_text") || !duck_port_text_valid(t,DUCK_REPLY_MAX,true))return false;
        size_t n=strlen(t); if(n>DUCK_REPLY_MAX-*len)return false;
        char *buf=realloc(*text,*len+n+1);if(!buf)return false;
        *text=buf;memcpy(buf+*len,t,n+1);*len+=n;
    }
    return true;
}
static esp_err_t parse_answer(const char *data,llm_response_t *r,replay_t *state)
{
    cJSON *root=parse_json(data);const cJSON *out=field(root,"output"), *item, *call=NULL;
    char *text=NULL;size_t n=0;bool reasoning_replayable=true;
    esp_err_t e=ESP_ERR_INVALID_RESPONSE;
    if(!cJSON_IsObject(root) || !eq(strfield(root,"status"),"completed") || (field(root,"object") && !eq(strfield(root,"object"),"response")) ||
       (field(root,"error") && !cJSON_IsNull(field(root,"error"))) || (field(root,"incomplete_details")&&!cJSON_IsNull(field(root,"incomplete_details"))) ||
       !cJSON_IsArray(out) || !out->child || cJSON_GetArraySize(out)>CONTENT_PARTS_MAX)goto done;
    cJSON_ArrayForEach(item,out){
        const char *kind=strfield(item,"type");
        if(!acceptable_item_status(item))goto done;
        if(eq(kind,"message")){if(!append_text(&text,&n,item))goto done;}
        else if(eq(kind,"reasoning")){
            /* Only opaque encrypted reasoning can accompany stateless tool replay. */
            const char *enc=strfield(item,"encrypted_content");if(!enc || !*enc)reasoning_replayable=false;
        }else if(eq(kind,"function_call")){
            const char *args=strfield(item,"arguments"), *id=strfield(item,"call_id");
            if(call || !eq(strfield(item,"name"),"device_status") || !valid_call_id(id) || !args || strlen(args)>64)goto done;
            cJSON *obj=parse_json(args);bool empty=cJSON_IsObject(obj)&&!obj->child;cJSON_Delete(obj);if(!empty)goto done;
            for(size_t j=0;j<state->count;++j)if(eq(id,state->turns[j].call_id))goto done;
            call=item;
        }else goto done;
    }
    if(call){
        if(state->count>=DUCKCLAW_AGENT_MAX_TOOL_ITER || !reasoning_replayable)goto done;
        char *serialized=cJSON_PrintUnformatted(out);char *args=strdup("{}");
        if(!serialized || !args || strlen(serialized)>RESPONSE_CAP){cJSON_free(serialized);free(args);e=ESP_ERR_NO_MEM;goto done;}
        const char *id=strfield(call,"call_id");strcpy(state->turns[state->count].call_id,id);state->turns[state->count++].items=serialized;
        strcpy(r->calls[0].id,id);strcpy(r->calls[0].name,"device_status");r->calls[0].input=args;r->calls[0].input_len=2;
        r->tool_use=true;r->call_count=1;e=ESP_OK;
        /* Any accompanying assistant text is already in exact wire replay. Keep
         * ABI tool blocks unambiguous until the final non-tool response. */
    }else if(n){r->text=text;r->text_len=n;text=NULL;e=ESP_OK;}
 done:free(text);cJSON_Delete(root);return e;
}

static void uuid_v4(char out[37])
{
    static const char hex[]="0123456789abcdef";uint8_t random[16];esp_fill_random(random,sizeof(random));
    random[6]=(random[6]&15u)|64u;random[8]=(random[8]&63u)|128u;size_t j=0;
    for(size_t i=0;i<sizeof(random);++i){if(i==4 || i==6 || i==8 || i==10)out[j++]='-';out[j++]=hex[random[i]>>4];out[j++]=hex[random[i]&15u];}
    out[j]=0;
}
typedef struct {bool seen,valid;} media_t;
static esp_err_t header_event(esp_http_client_event_t *event)
{
    media_t *media=event->user_data;
    if(event->event_id==HTTP_EVENT_ON_HEADER && event->header_key && !strcasecmp(event->header_key,"content-type")){
        const char *v=event->header_value; bool valid=false;
        if(v){while(*v==' ' || *v=='\t')++v; if(!strncasecmp(v,"application/json",16)){
            v+=16;while(*v==' '||*v=='\t')++v;
            valid=!*v || !strcasecmp(v,"; charset=utf-8") || !strcasecmp(v,";charset=utf-8");
        }}
        media->valid=!media->seen && valid;media->seen=true;
    }
    return ESP_OK;
}
static esp_err_t https_post(const char *body,char *response)
{
    media_t media={0};
    const esp_http_client_config_t config={.url=DUCK_RESPONSES_URL,.method=HTTP_METHOD_POST,.timeout_ms=12000,
        .disable_auto_redirect=true,.max_authorization_retries=-1,.transport_type=HTTP_TRANSPORT_OVER_SSL,
        .crt_bundle_attach=esp_crt_bundle_attach,.event_handler=header_event,.user_data=&media,.buffer_size=1536,
        .buffer_size_tx=1536};
    esp_http_client_handle_t client=esp_http_client_init(&config);if(!client)return ESP_ERR_NO_MEM;
    char auth[DUCK_BOARD_AUTH_SIZE]=DUCK_BOARD_AUTH_SCHEME;
    memcpy(auth+sizeof(DUCK_BOARD_AUTH_SCHEME)-1,cfg->board_key_hex,sizeof(cfg->board_key_hex));
    esp_err_t e=esp_http_client_set_header(client,"Authorization",auth);
    duck_voice_wipe(auth,sizeof(auth));
    char key[37];uuid_v4(key);
    if(e==ESP_OK)e=esp_http_client_set_header(client,"Idempotency-Key",key);
    if(e==ESP_OK)e=esp_http_client_set_header(client,"Content-Type","application/json");
    if(e==ESP_OK)e=esp_http_client_set_header(client,"Accept","application/json");
    /* Manual open/write/read once: no esp_http_client_perform redirects/auth loop. */
    const int64_t deadline=esp_timer_get_time()+INT64_C(45000000);
    size_t len=strlen(body),off=0;
    if(e==ESP_OK)e=esp_http_client_open(client,(int)len);
    while(e==ESP_OK && off<len && esp_timer_get_time()<deadline){int k=esp_http_client_write(client,body+off,(int)(len-off));if(k<=0)e=ESP_FAIL;else off+=(size_t)k;}
    if(e==ESP_OK && off!=len)e=ESP_ERR_TIMEOUT;
    if(e==ESP_OK){
        int64_t length=esp_http_client_fetch_headers(client);int status=esp_http_client_get_status_code(client);
        atomic_store(&last_status,status);
        if(length<0 || status!=200 || !media.valid || length>RESPONSE_CAP)e=ESP_ERR_INVALID_RESPONSE;
    }
    off=0;
    while(e==ESP_OK && esp_timer_get_time()<deadline){int k=esp_http_client_read(client,response+off,(int)(RESPONSE_CAP+1-off));
        if(k<0){e=ESP_FAIL;break;}if(!k)break;off+=(size_t)k;if(off>RESPONSE_CAP){e=ESP_ERR_INVALID_SIZE;break;}}
    if(e==ESP_OK && (!off || !esp_http_client_is_complete_data_received(client) || memchr(response,0,off)))e=ESP_ERR_INVALID_RESPONSE;
    if(e==ESP_OK)response[off]=0;
    esp_http_client_cleanup(client);return e;
}
esp_err_t llm_chat_tools(const char *system,cJSON *messages,const char *spec,llm_response_t *resp)
{
    if(!resp)return ESP_ERR_INVALID_ARG;
    *resp=(llm_response_t){0};atomic_store(&last_status,0);
    esp_err_t e=ESP_ERR_INVALID_ARG;
    if(cfg && system && messages && spec && duck_board_key_valid(cfg->board_key_hex)){
        const cJSON *last=messages->child?messages->child->prev:NULL;
        if(last && cJSON_IsString(field(last,"content"))) forget_turns(&local_replay); /* fresh externally initiated turn */
        char *body=request_body(system,messages,spec,&local_replay,false,false);
        if(body){char *response=heap_caps_malloc(RESPONSE_CAP+1,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
            e=response?https_post(body,response):ESP_ERR_NO_MEM;
            if(e==ESP_OK)e=parse_answer(response,resp,&local_replay);
            free(response);cJSON_free(body);}
    }
    if(e!=ESP_OK || !resp->tool_use)forget_turns(&local_replay);
    return e;
}
static bool voice_text(cJSON *messages,const char *text)
{
    cJSON *item=append_object(messages);
    return item && cJSON_AddStringToObject(item,"role","user") && cJSON_AddStringToObject(item,"content",text);
}

/* Adapt the original DuckClaw tool blocks to the same input_items() path;
 * only its retained exact output items become provider wire JSON. */
static bool voice_tool(cJSON *messages,const llm_tool_call_t *call)
{
    char output[192];
    if(tool_registry_execute(call->name,call->input,output,sizeof(output))!=ESP_OK)return false;
    cJSON *asst=append_object(messages), *content=NULL, *use=NULL;
    if(!asst || !cJSON_AddStringToObject(asst,"role","assistant") ||
       !(content=cJSON_AddArrayToObject(asst,"content")) || !(use=append_object(content)) ||
       !cJSON_AddStringToObject(use,"type","tool_use") || !cJSON_AddStringToObject(use,"id",call->id) ||
       !cJSON_AddStringToObject(use,"name",call->name))return false;
    cJSON *args=parse_json(call->input);
    if(!args || !cJSON_AddItemToObject(use,"input",args)){cJSON_Delete(args);return false;}
    cJSON *user=append_object(messages), *result=NULL;
    return user && cJSON_AddStringToObject(user,"role","user") &&
        (content=cJSON_AddArrayToObject(user,"content")) && (result=append_object(content)) &&
        cJSON_AddStringToObject(result,"type","tool_result") &&
        cJSON_AddStringToObject(result,"tool_use_id",call->id) && cJSON_AddStringToObject(result,"content",output);
}

typedef struct {
    replay_t *replay;
    llm_response_t *reply;
    bool initial, can_continue, valid;
} voice_check_t;

static bool voice_metadata(void *context,const char *json,const duck_voice_step_t *step)
{
    voice_check_t *m=context;
    /* Only the first step carries the ASR transcript; DR01 continuation
     * frames repeat no transcript, so do not require one there. */
    if(m->valid || (m->initial && !duck_port_text_valid(step->transcript,DUCK_VOICE_TRANSCRIPT_MAX,true)) ||
       parse_answer(json,m->reply,m->replay)!=ESP_OK)return false;
    m->valid=m->reply->tool_use?(m->can_continue && duck_voice_token_valid(step->continuation)):!step->continuation[0];
    return m->valid;
}

int duck_port_voice_run(uint8_t **wav,bool (*active)(int64_t),duck_voice_exchange_t exchange,duck_voice_result_t **out)
{
    if(!out)return 0;
    *out=NULL;
    if(!cfg || !wav || !*wav || !active || !exchange || !duck_board_key_valid(cfg->board_key_hex))return 0;
    const int64_t deadline=esp_timer_get_time()+DUCK_VOICE_TURN_BUDGET_US;
    /* Keep the TLS, JSON and I2S call chains off the large per-turn buffers.
     * The worker itself still uses internal RAM for flash-safe I/O. */
    typedef struct {
        replay_t replay;
        char system[DUCKCLAW_CONTEXT_BUF_SIZE], transcript[DUCK_VOICE_TRANSCRIPT_MAX+1];
        char continuation[DUCK_VOICE_CONT_LEN+1];
        duck_voice_step_t step;
        llm_response_t reply;
    } voice_scratch_t;
    voice_scratch_t *work=heap_caps_malloc(sizeof(*work),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!work)return 0;
    memset(work,0,sizeof(*work));
    duck_voice_step_t *step=&work->step;
    llm_response_t *reply=&work->reply;
    char *history=heap_caps_malloc(DUCKCLAW_LLM_STREAM_BUF_SIZE,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    cJSON *messages=NULL;
    const char *spec=tool_registry_get_tools_json();
    int status=0;
    if(history && duck_port_voice_history(history,DUCKCLAW_LLM_STREAM_BUF_SIZE)==ESP_OK)
        messages=parse_json(history);
    if(history){duck_voice_wipe(history,DUCKCLAW_LLM_STREAM_BUF_SIZE);free(history);}
    if(!cJSON_IsArray(messages) || cJSON_GetArraySize(messages)>DUCKCLAW_AGENT_MAX_HISTORY ||
       context_build_system_prompt(work->system,sizeof(work->system))!=ESP_OK)goto done;
    for(unsigned i=0;i<DUCK_VOICE_MAX_STEPS && active(deadline);i++){
        bool initial=i==0;
        char *body=request_body(work->system,messages,spec,&work->replay,true,initial);
        if(!body)break;
        voice_check_t check={.replay=&work->replay,.reply=reply,.initial=initial,.can_continue=i+1<DUCK_VOICE_MAX_STEPS};
        status=exchange(cfg->board_key_hex,body,initial?NULL:work->continuation,wav,active,deadline,step,voice_metadata,&check);
        duck_voice_wipe(body,strlen(body));cJSON_free(body);
        if(status!=200){llm_response_free(reply);duck_voice_step_clear(step);break;}
        status=0;
        bool valid=check.valid && active(deadline);
        if(valid && initial){
            memcpy(work->transcript,step->transcript,strlen(step->transcript)+1);
            if(reply->tool_use)valid=voice_text(messages,work->transcript);
        }
        bool keep_going=false;
        if(valid && reply->tool_use){
            if(voice_tool(messages,&reply->calls[0])){
                memcpy(work->continuation,step->continuation,sizeof(work->continuation));
                keep_going=true;
            }
        }else if(valid && (step->playout!=DUCK_BUFFERED || (step->clip.data && step->clip.bytes))){
            duck_voice_result_t *finished=heap_caps_malloc(sizeof(*finished),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
            if(finished){
                finished->playout=step->playout;
                finished->clip=step->clip;
                step->clip=(duck_voice_clip_t){0};
                duck_voice_pair_t *pair=&finished->text;
                pair->user_len=strlen(work->transcript);
                pair->assistant_len=reply->text_len;
                memcpy(pair->user,work->transcript,pair->user_len+1);
                memcpy(pair->assistant,reply->text,pair->assistant_len+1);
                *out=finished;status=200;
            }
        }
        llm_response_free(reply);duck_voice_step_clear(step);
        if(!keep_going)break;
    }
 done:
    cJSON_Delete(messages);forget_turns(&work->replay);
    duck_voice_wipe(work,sizeof(*work));free(work);
    return status;
}

void llm_response_free(llm_response_t *resp)
{
    if(!resp)return;
    free(resp->text);for(int i=0;i<resp->call_count;i++)free(resp->calls[i].input);*resp=(llm_response_t){0};
}
