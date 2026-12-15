/* I/O policy for the pinned native DuckClaw agent: USB-only, volatile history,
 * no persistent conversation, no files/shell/network proxy or motion tools. */
#include "duck_voice.h"
#include <stdatomic.h>
#include "agent/agent_loop.h"
#include "agent/context_builder.h"
#include "bus/message_bus.h"
#include "memory/session_mgr.h"
#include "tools/tool_registry.h"
#include "duckclaw_config.h"
#include "esp_timer.h"
#include "freertos/event_groups.h"
#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static EventGroupHandle_t boot;
static const char session[] = "local-usb";
static const char tool_spec[] = "[{\"name\":\"device_status\",\"description\":\"Read the current DuckClaw AI mode and uptime; no arguments or side effects.\",\"input_schema\":{\"type\":\"object\",\"properties\":{},\"additionalProperties\":false}}]";

typedef struct { const char *role; char *text; } item_t;
static item_t memory[DUCKCLAW_AGENT_MAX_HISTORY];
static size_t used;
/* Only one dispatcher consumes USB and owns completion. IDLE -> TEXT before
 * submitting to the vendor queue; all vendor history access finishes before
 * the outbound queue send. Its dequeue establishes the handoff back to IDLE.
 * IDLE -> VOICE before worker creation; capture completion (under the ASR
 * lock) precedes playback and release. No other task reads/writes history. */
enum {HISTORY_IDLE, HISTORY_TEXT, HISTORY_VOICE};
static atomic_int owner;
static bool claim(int kind)
{
    int idle=HISTORY_IDLE;
    return atomic_compare_exchange_strong(&owner,&idle,kind);
}

static void append_owned(const char *role,char *copy)
{
    if(used == DUCKCLAW_AGENT_MAX_HISTORY) {
        free(memory[0].text); --used; memmove(memory,memory+1,used*sizeof(*memory));
    }
    memory[used++]=(item_t){role,copy};
}

bool duck_port_text_valid(const char *text, size_t limit, bool multiline)
{
    if (!text) return false;
    size_t n = strnlen(text, limit + 1);
    if (!n || n > limit) return false;
    const unsigned char *p = (const unsigned char *)text, *end = p + n;
    while (p < end) {
        uint32_t u = *p++, min = 0; int extra = 0;
        if (u >= 0xf0 && u <= 0xf4) { u &= 7; extra = 3; min = 0x10000; }
        else if (u >= 0xe0 && u <= 0xef) { u &= 15; extra = 2; min = 0x800; }
        else if (u >= 0xc2 && u <= 0xdf) { u &= 31; extra = 1; min = 0x80; }
        else if (u >= 0x80) return false;
        while (extra--) { if (p == end || (*p & 0xc0) != 0x80) return false; u = (u << 6) | (*p++ & 63); }
        if (u < min || (u >= 0xd800 && u <= 0xdfff) || u > 0x10ffff ||
            ((u < 32) && !(multiline && (u == '\n' || u == '\t'))) || (u >= 0x7f && u <= 0x9f) ||
            (u >= 0x2028 && u <= 0x202e) || (u >= 0x2066 && u <= 0x2069)) return false;
    }
    return true;
}

esp_err_t context_build_system_prompt(char *buf, size_t size)
{
    static const char prompt[] = "你是板载 FlashDuck DuckClaw 对话助手。通过本地 USB 与用户交流。只可使用只读 device_status 工具。你不能控制舵机、访问文件或执行网络命令。简洁、真实地回答，不虚构动作。";
    if (!buf || size < sizeof(prompt)) return ESP_ERR_INVALID_SIZE;
    memcpy(buf, prompt, sizeof(prompt)); return ESP_OK;
}

esp_err_t session_append(const char *id, const char *role, const char *content)
{
    bool user = role && !strcmp(role, "user");
    if (!id || strcmp(id, session) || (!user && (!role || strcmp(role,"assistant"))) ||
        !duck_port_text_valid(content, user ? DUCK_USB_TEXT_MAX : DUCK_REPLY_MAX, !user)) return ESP_ERR_INVALID_ARG;
    char *copy = strdup(content);
    if (!copy) return ESP_ERR_NO_MEM;
    if(atomic_load(&owner)!=HISTORY_TEXT){free(copy);return ESP_ERR_INVALID_STATE;}
    append_owned(user ? "user" : "assistant",copy);
    return ESP_OK;
}

esp_err_t session_get_history_json(const char *id, char *buf, size_t size, int max_msgs)
{
    if (!id || strcmp(id,session) || !buf || size < 3 || max_msgs < 0) return ESP_ERR_INVALID_ARG;
    memcpy(buf,"[]",3);
    cJSON *history = cJSON_CreateArray(); bool ok = history != NULL;
    size_t first = used > (size_t)max_msgs ? used - (size_t)max_msgs : 0;
    for (size_t i = first; ok && i < used; ++i) {
        cJSON *entry = cJSON_CreateObject();
        ok = entry && cJSON_AddStringToObject(entry,"role",memory[i].role) &&
             cJSON_AddStringToObject(entry,"content",memory[i].text) && cJSON_AddItemToArray(history,entry);
        if (!ok) cJSON_Delete(entry);
    }
    if (ok) ok = cJSON_PrintPreallocated(history,buf,(int)size,false);
    cJSON_Delete(history);
    if (!ok) memcpy(buf,"[]",3);
    return ok ? ESP_OK : ESP_ERR_NO_MEM;
}

bool duck_port_voice_claim(void) {return boot && claim(HISTORY_VOICE);}

esp_err_t duck_port_voice_history(char *buf,size_t size)
{
    if(atomic_load(&owner)!=HISTORY_VOICE)return ESP_ERR_INVALID_STATE;
    return session_get_history_json(session,buf,size,DUCKCLAW_AGENT_MAX_HISTORY);
}

bool duck_port_voice_finish(const duck_voice_pair_t *pair)
{
    if(atomic_load(&owner)!=HISTORY_VOICE)return false;
    bool ok=!pair;
    if(pair && duck_port_text_valid(pair->user,DUCK_USB_TEXT_MAX,true) &&
       duck_port_text_valid(pair->assistant,DUCK_REPLY_MAX,true) &&
       strlen(pair->user)==pair->user_len && strlen(pair->assistant)==pair->assistant_len){
        char *user=strdup(pair->user),*assistant=strdup(pair->assistant);
        if(user && assistant){append_owned("user",user);append_owned("assistant",assistant);ok=true;}
        else {free(user);free(assistant);}
    }
    atomic_store(&owner,HISTORY_IDLE);
    return ok;
}

const char *tool_registry_get_tools_json(void) { return tool_spec; }
esp_err_t tool_registry_execute(const char *name, const char *args, char *out, size_t size)
{
    if (!out || size < 32) return ESP_ERR_INVALID_SIZE;
    snprintf(out,size,"{\"error\":\"unsupported\"}");
    if (!name || strcmp(name,"device_status") || !args || strnlen(args,65)>64) return ESP_ERR_NOT_SUPPORTED;
    cJSON *params = cJSON_ParseWithOpts(args,NULL,true);
    bool empty = cJSON_IsObject(params) && !params->child;
    cJSON_Delete(params);
    if (!empty) return ESP_ERR_INVALID_ARG;
    int n = snprintf(out,size,"{\"mode\":\"ai\",\"agent\":\"DuckClaw\",\"motion\":false,\"uptime_s\":%lld}",
                     (long long)(esp_timer_get_time()/1000000));
    return n>=0 && (size_t)n<size ? ESP_OK : ESP_ERR_INVALID_SIZE;
}

void duck_port_core_online(bool ok) { xEventGroupSetBits(boot, ok ? 1 : 2); }
esp_err_t duck_port_start(const duck_ai_config_t *config)
{
    if (boot || !config) return ESP_ERR_INVALID_STATE;
    boot = xEventGroupCreate(); if (!boot) return ESP_ERR_NO_MEM;
    duck_port_llm_configure(config);
    esp_err_t err = message_bus_init();
    if (err == ESP_OK) err = agent_loop_init();
    if (err == ESP_OK) err = agent_loop_start();
    if (err != ESP_OK) return err;
    return (xEventGroupWaitBits(boot,3,pdFALSE,pdFALSE,pdMS_TO_TICKS(5000)) & 1) ? ESP_OK : ESP_FAIL;
}

esp_err_t duck_port_submit(const char *text)
{
    if (!duck_port_text_valid(text,DUCK_USB_TEXT_MAX,false)) return ESP_ERR_INVALID_ARG;
    if(!boot || !claim(HISTORY_TEXT))return ESP_ERR_INVALID_STATE;
    duckclaw_msg_t msg = {.channel="usb", .chat_id="local-usb", .content=strdup(text)};
    if (!msg.content){atomic_store(&owner,HISTORY_IDLE);return ESP_ERR_NO_MEM;}
    esp_err_t err=message_bus_push_inbound(&msg);
    if (err != ESP_OK){free(msg.content);atomic_store(&owner,HISTORY_IDLE);}
    return err;
}

char *duck_port_take_reply(void)
{
    if(atomic_load(&owner)!=HISTORY_TEXT)return NULL;
    duckclaw_msg_t msg = {0};
    if (message_bus_pop_outbound(&msg, 0) != ESP_OK) return NULL;
    char *text=msg.content; msg.content=NULL; message_bus_free_msg(&msg);
    atomic_store(&owner,HISTORY_IDLE);return text;
}
