/* Host peripherals only: a one-slot pthread queue/task shim plus an in-process
 * fake LLM. The code under test (generated Agent, message bus, port, and
 * cJSON) is compiled unchanged by test-agent-loop.py as separate objects. */
#include "host_api.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "duck_port.h"
#include "duck_voice.h"
#include "duckclaw_config.h"
#include "llm/llm_proxy.h"
#include "bus/message_bus.h"
#include "memory/session_mgr.h"

struct HostQueue { duckclaw_msg_t slot; bool full; };
static struct HostQueue qs[2];
static unsigned queue_count, events, idle_generation;
static bool stopped, inject_no_mem;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static pthread_t worker;
static void (*task)(void *);
static unsigned scratch_calls;
static void *scratch[3];
static int calls, freed_responses, configured, turn;
static _Atomic int json_allocs;

static void *json_malloc(size_t n) { void *p=malloc(n); if(p) ++json_allocs; return p; }
static void json_free(void *p) { if(p) --json_allocs; free(p); }
void *heap_caps_calloc(size_t n,size_t sz,unsigned caps) {
    assert(caps==MALLOC_CAP_SPIRAM && scratch_calls<3);
    unsigned i=scratch_calls++;
    return scratch[i]=inject_no_mem && i==1 ? NULL : calloc(n,sz);
}
size_t heap_caps_get_free_size(unsigned caps) { assert(caps==MALLOC_CAP_SPIRAM);return 100000; }
uint64_t esp_timer_get_time(void){return 42000000;}
QueueHandle_t xQueueCreate(unsigned len,size_t size){
    assert(len==1 && size==sizeof(duckclaw_msg_t) && queue_count<2);return &qs[queue_count++];
}
int xQueueSend(QueueHandle_t q,const void *val,TickType_t t){
    (void)t;pthread_mutex_lock(&mu);int ok=!q->full;
    if(ok){memcpy(&q->slot,val,sizeof(q->slot));q->full=true;pthread_cond_broadcast(&cv);}
    pthread_mutex_unlock(&mu);return ok;
}
int xQueueReceive(QueueHandle_t q,void *val,TickType_t t){
    pthread_mutex_lock(&mu);
    if(!q->full && t==portMAX_DELAY){
        assert(q==&qs[0]);++idle_generation;pthread_cond_broadcast(&cv);
        while(!q->full && !stopped) pthread_cond_wait(&cv,&mu);
    }
    if(stopped){pthread_mutex_unlock(&mu);pthread_exit(NULL);}
    int ok=q->full;
    if(ok){memcpy(val,&q->slot,sizeof(q->slot));q->full=false;}
    pthread_mutex_unlock(&mu);return ok;
}
EventGroupHandle_t xEventGroupCreate(void){return &events;}
unsigned xEventGroupSetBits(EventGroupHandle_t ev,unsigned n){
    pthread_mutex_lock(&mu);*ev|=n;unsigned v=*ev;pthread_cond_broadcast(&cv);pthread_mutex_unlock(&mu);return v;
}
unsigned xEventGroupWaitBits(EventGroupHandle_t ev,unsigned flags,int clr,int all,TickType_t t){
    assert(!clr && !all && t>0);pthread_mutex_lock(&mu);
    while(!(*ev & flags)) pthread_cond_wait(&cv,&mu);
    unsigned v=*ev;pthread_mutex_unlock(&mu);return v;
}
static void *entry(void *arg){task(arg);return NULL;}
int xTaskCreatePinnedToCore(void (*fn)(void *),const char *name,unsigned stack,void *arg,unsigned prio,void *handle,unsigned core){
    (void)prio;(void)handle;assert(fn && name && stack>0 && core==0);task=fn;
    return pthread_create(&worker,NULL,entry,arg)==0 ? pdPASS : 0;
}
void vTaskDelete(void *self){assert(!self);pthread_exit(NULL);}

void duck_port_llm_configure(const duck_ai_config_t *cfg){assert(cfg && !cfg->board_key_hex[0]);configured++;}
static cJSON *get(const cJSON *o,const char *k){cJSON *item=cJSON_GetObjectItemCaseSensitive(o,k);assert(item);return item;}
static const char *text(const cJSON *o,const char *k){const char *str=cJSON_GetStringValue(get(o,k));assert(str);return str;}
static const char *tool_name(void){return turn==1 ? "self.otto.action" : "device_status";}
static const char *tool_input(void){return turn==2 ? "{\"direction\":\"left\"}" : "{}";}
static void content(char *buf,size_t n,const char *prefix,int idx){assert(snprintf(buf,n,"%s #%d",prefix,idx)>0);}

esp_err_t llm_chat_tools(const char *system,cJSON *messages,const char *tools,llm_response_t *resp){
    assert(configured==1 && system && strstr(system,"DuckClaw") && cJSON_IsArray(messages));
    cJSON *spec=cJSON_Parse(tools); assert(cJSON_IsArray(spec) && cJSON_GetArraySize(spec)==1);
    assert(!strcmp(text(cJSON_GetArrayItem(spec,0),"name"),"device_status"));cJSON_Delete(spec);
    memset(resp,0,sizeof(*resp));
    const int kept=(turn*2>DUCKCLAW_AGENT_MAX_HISTORY)?DUCKCLAW_AGENT_MAX_HISTORY:turn*2;
    char expected[64];
    for(int i=0;i<kept;i++){
        const int k=turn*2-kept+i;
        cJSON *r=cJSON_GetArrayItem(messages,i);bool user=(k%2)==0;
        assert(!strcmp(text(r,"role"),user?"user":"assistant"));
        content(expected,sizeof expected,user?"usb status":"agent reply",k/2);
        assert(!strcmp(text(r,"content"),expected));
    }
    cJSON *current=cJSON_GetArrayItem(messages,kept);
    content(expected,sizeof expected,"usb status",turn);
    assert(!strcmp(text(current,"role"),"user") && !strcmp(text(current,"content"),expected));
    int call=calls++;
    if(call==0){
        assert(cJSON_GetArraySize(messages)==kept+1);
        if(turn==6)return ESP_FAIL; /* handled by the generated loop, not this stub */
        resp->tool_use=true;resp->call_count=1;
        llm_tool_call_t *t=&resp->calls[0]; strcpy(t->id,"status-42");strcpy(t->name,tool_name());
        t->input=strdup(tool_input());assert(t->input);t->input_len=strlen(t->input);
    }else{
        assert(call==1 && cJSON_GetArraySize(messages)==kept+3);
        cJSON *asst=cJSON_GetArrayItem(messages,kept+1), *asst_blocks=get(asst,"content");
        assert(!strcmp(text(asst,"role"),"assistant") && cJSON_GetArraySize(asst_blocks)==1);
        cJSON *use=cJSON_GetArrayItem(asst_blocks,0);assert(!strcmp(text(use,"type"),"tool_use"));
        assert(!strcmp(text(use,"name"),tool_name()) && !strcmp(text(use,"id"),"status-42"));
        cJSON *parsed_input=cJSON_Parse(tool_input());assert(cJSON_Compare(get(use,"input"),parsed_input,true));cJSON_Delete(parsed_input);
        cJSON *user=cJSON_GetArrayItem(messages,kept+2), *blocks=get(user,"content");
        assert(!strcmp(text(user,"role"),"user") && cJSON_GetArraySize(blocks)==1);
        cJSON *res=cJSON_GetArrayItem(blocks,0);assert(!strcmp(text(res,"type"),"tool_result"));
        assert(!strcmp(text(res,"tool_use_id"),text(use,"id")));
        cJSON *result=cJSON_Parse(text(res,"content"));assert(cJSON_IsObject(result));
        if(turn==1 || turn==2){assert(!strcmp(text(result,"error"),"unsupported"));assert(!cJSON_HasObjectItem(result,"mode"));}
        else {assert(!strcmp(text(result,"mode"),"ai") && !strcmp(text(result,"agent"),"DuckClaw"));
            assert(cJSON_IsFalse(get(result,"motion")) && cJSON_GetNumberValue(get(result,"uptime_s"))==42);}
        cJSON_Delete(result);content(expected,sizeof expected,"agent reply",turn);
        resp->text=strdup(expected);assert(resp->text);resp->text_len=strlen(resp->text);
    }
    return ESP_OK;
}
void llm_response_free(llm_response_t *resp){
    free(resp->text);for(int i=0;i<resp->call_count;i++)free(resp->calls[i].input);
    memset(resp,0,sizeof(*resp));++freed_responses;
}
static void wait_idle(unsigned generation){
    pthread_mutex_lock(&mu);while(idle_generation<generation)pthread_cond_wait(&cv,&mu);pthread_mutex_unlock(&mu);
}
int main(int argc,char **argv){
    inject_no_mem=argc==2 && !strcmp(argv[1],"no-scratch-memory");
    cJSON_Hooks hooks={json_malloc,json_free}; cJSON_InitHooks(&hooks);
    duck_ai_config_t cfg={0};esp_err_t start=duck_port_start(&cfg);
    if(inject_no_mem){assert(start!=ESP_OK);assert(pthread_join(worker,NULL)==0);assert(calls==0);
        puts("PASS: scratch allocation failure does not announce a ready Agent or call model");return 0;}
    assert(start==ESP_OK);wait_idle(1);assert(duck_port_take_reply()==NULL);
    assert(duck_port_submit("")==ESP_ERR_INVALID_ARG && duck_port_submit("two\nlines")==ESP_ERR_INVALID_ARG);
    for(turn=0;turn<7;turn++){
        char msg[64],expected[64];content(msg,sizeof msg,"usb status",turn);calls=freed_responses=0;
        assert(duck_port_submit(msg)==ESP_OK);
        wait_idle((unsigned)turn+2); /* loop freed msg + temporary JSON and waits for next work */
        assert(!duck_port_voice_claim()); /* history remains leased until reply dequeue */
        char *reply=duck_port_take_reply();assert(reply);
        if(turn<6){content(expected,sizeof expected,"agent reply",turn);assert(!strcmp(reply,expected));assert(calls==2 && freed_responses==2);}
        else {assert(!strcmp(reply,"Sorry, I encountered an error.") && calls==1 && freed_responses==0);}
        free(reply); assert(duck_port_take_reply()==NULL && atomic_load(&json_allocs)==0);
    }
    char before[4096], after[4096];
    const duck_voice_pair_t pair={.user="voice\ntranscript", .assistant="voice reply", .user_len=16, .assistant_len=11};
    assert(duck_port_voice_history(before,sizeof(before))==ESP_ERR_INVALID_STATE);
    assert(duck_port_voice_claim() && !duck_port_voice_claim());
    assert(duck_port_submit("busy")==ESP_ERR_INVALID_STATE);
    assert(duck_port_voice_history(before,sizeof(before))==ESP_OK && duck_port_voice_finish(NULL));
    duck_voice_pair_t malformed=pair;malformed.user_len--;
    assert(duck_port_voice_claim() && !duck_port_voice_finish(&malformed));
    assert(duck_port_voice_claim() && duck_port_voice_history(after,sizeof(after))==ESP_OK && !strcmp(before,after));
    assert(duck_port_voice_finish(&pair));
    assert(duck_port_voice_claim() && duck_port_voice_history(after,sizeof(after))==ESP_OK);
    cJSON *old=cJSON_Parse(before),*newer=cJSON_Parse(after);
    assert(cJSON_GetArraySize(old)==6 && cJSON_GetArraySize(newer)==6);
    for(int i=0;i<4;i++)assert(cJSON_Compare(cJSON_GetArrayItem(old,i+2),cJSON_GetArrayItem(newer,i),true));
    const cJSON *u=cJSON_GetArrayItem(newer,4),*a=cJSON_GetArrayItem(newer,5);
    assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(u,"role")),"user"));
    assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(a,"role")),"assistant"));
    assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(u,"content")),pair.user));
    assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(a,"content")),pair.assistant));
    cJSON_Delete(old);cJSON_Delete(newer);assert(duck_port_voice_finish(NULL));
    assert(atomic_load(&json_allocs)==0);
    pthread_mutex_lock(&mu);stopped=true;pthread_cond_broadcast(&cv);pthread_mutex_unlock(&mu);
    assert(pthread_join(worker,NULL)==0);for(unsigned i=0;i<3;i++)free(scratch[i]);
    puts("PASS: real generated ReAct C loop + real USB port/bus; read-only tool use, forbidden tool/bad args, six-message shared text/voice history and lease ownership, model failure; mocked RTOS + model, no USB or network");
}
