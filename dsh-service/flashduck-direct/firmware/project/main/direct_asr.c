/* Explicit USB turns or one complete, locally classified wake utterance.
 * No LAN endpoint, transcript/audio logs, files or automatic retries. */
#include "direct_asr.h"
#include "direct_responses_voice.h"
#include "direct_asr_wire.h"
#include "direct_app.h"
#include "duck_port.h"
#include "duck_json.h"
#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define ASR_URL "https://pie.meetlife.com.cn/pi-api/api/asr/transcriptions"
#define BODY_LIMIT 4096u
#define IO_TIMEOUT_MS 8000
#define CAPTURE_DEADLINE_MS 7000u
#define UPLOAD_BUDGET_US INT64_C(45000000)
#define ASR_UPLOAD_STACK_BYTES 8192u
/* The stack-heavy Opus encode runs in its own PSRAM-backed task. The
 * network, tool and playback code stays on this internal-RAM stack. */
#define VOICE_UPLOAD_STACK_BYTES 12288u

typedef enum { IDLE, ARMED, RECORDING, QUEUED, SENDING, DONE } phase_t;
static SemaphoreHandle_t lock;
static bool source_up, playback_hold, cancelled, interrupted;
static phase_t phase;
static TaskHandle_t worker;
static const char *token; /* legacy ASR only */
static bool voice_turn;
static duck_voice_result_t *voice_result;
static uint8_t *wav; /* PSRAM, worker frees after terminal result. */
static size_t used, drain;
static char result[DIRECT_ASR_TEXT_MAX+1];
static int result_status;
static void take(void) { xSemaphoreTake(lock,portMAX_DELAY); }
static void give(void) { xSemaphoreGive(lock); }
static void wipe(void *v,size_t n) { volatile uint8_t *p=v; while(n--) *p++=0; }

/* Called once from app_main/direct_voice_start before either consumer task. */
esp_err_t direct_asr_init(void)
{
    if(!lock) lock=xSemaphoreCreateMutex();
    return lock?ESP_OK:ESP_ERR_NO_MEM;
}
static void cancel_locked(void)
{
    if(phase==IDLE) return;
    cancelled=true;
    if(phase==DONE) { wipe(result,sizeof(result)); result_status=0; }
    if(worker) xTaskNotifyGive(worker);
}
void direct_asr_cancel(void)
{
    if(!lock) return;
    take(); cancel_locked(); give();
}
void direct_asr_cancel_pending_voice(void)
{
    if(!lock) return;
    take();
    /* Network loss must not discard a validated reply published just after
     * the turn owner polled. Explicit mode/source cancellation stays stronger. */
    if(voice_turn && phase!=DONE) cancel_locked();
    give();
}
void direct_asr_source_ready(bool available)
{
    if(!lock) return;
    take(); source_up=available; if(!available) cancel_locked(); give();
}
bool direct_asr_hold_for_playback(bool voice_response)
{
    if(!lock) return false;
    take();
    const bool eligible=voice_response?(phase==SENDING && voice_turn && !wav && !cancelled):phase==IDLE;
    const bool ok=source_up && !playback_hold && eligible;
    if(ok) playback_hold=true;
    give(); return ok;
}
bool direct_asr_interrupt_playback(void)
{
    if(!lock) return false;
    take();
    const bool ok=phase==SENDING && voice_turn && playback_hold && !cancelled && !interrupted;
    if(ok) interrupted=true;
    give(); return ok;
}
void direct_asr_source_paused(void)
{
    if(!lock) return;
    take(); source_up=false; give();
}
void direct_asr_release_playback(void)
{
    if(!lock) return;
    take(); playback_hold=false; give();
}
void direct_asr_feed(const int16_t *pcm,size_t count)
{
    if(!lock || !pcm || !count || count>DUCK_ASR_HZ) return;
    take();
    if(!cancelled && source_up && !playback_hold) {
        if(phase==ARMED) phase=RECORDING; /* skip whole already-in-flight frame */
        else if(phase==RECORDING && duck_asr_append(wav,&used,&drain,pcm,count)==DUCK_ASR_SAMPLES) {
            phase=QUEUED; xTaskNotifyGive(worker);
        }
    }
    give();
}
static bool can_upload(int64_t deadline)
{
    if(esp_timer_get_time()>=deadline || !direct_app_ai_active()) return false;
    take();
    const bool ok=phase==SENDING && !cancelled && !interrupted && (playback_hold?voice_turn:source_up);
    give(); return ok;
}
static bool send_bytes(esp_http_client_handle_t c,const uint8_t *p,size_t n,int64_t deadline)
{
    while(n) {
        if(!can_upload(deadline)) return false;
        size_t chunk=n>2048?2048:n;
        int k=esp_http_client_write(c,(const char *)p,(int)chunk);
        if(k<=0 || (size_t)k>chunk) return false;
        p+=k; n-=(size_t)k;
    }
    return true;
}
static bool parse_text(char *json,size_t n,char out[DIRECT_ASR_TEXT_MAX+1])
{
    /* cJSON exposes C strings; reject embedded/escaped NUL rather than accepting
     * an incomplete transcript through a C-string truncation. */
    if(!n || memchr(json,0,n)) return false;
    json[n]=0;
    if(strstr(json,"\\u0000")) return false;
    cJSON *root=duck_port_parse_json(json);
    cJSON *field=cJSON_GetObjectItemCaseSensitive(root,"text");
    const char *s=cJSON_GetStringValue(field);
    bool ok=cJSON_IsObject(root) && duck_port_text_valid(s,DIRECT_ASR_TEXT_MAX,false) && s[strspn(s," ")];
    for(const cJSON *v=field?field->next:NULL; ok && v; v=v->next)
        if(v->string && !strcmp(v->string,"text")) ok=false;
    if(ok) memcpy(out,s,strlen(s)+1);
    cJSON_Delete(root); return ok;
}
typedef struct { bool seen, valid; } asr_media_t;
static esp_err_t asr_header(esp_http_client_event_t *e)
{
    if (e->event_id==HTTP_EVENT_ON_HEADER && e->header_key && !strcasecmp(e->header_key,"Content-Type")) {
        asr_media_t *m=e->user_data;
        const char *v=e->header_value;
        m->valid=!m->seen && v && (!strcasecmp(v,"application/json") ||
                 !strcasecmp(v,"application/json; charset=utf-8") || !strcasecmp(v,"application/json;charset=utf-8"));
        m->seen=true;
    }
    return ESP_OK;
}
/* Caller understands cancellation cannot take back bytes already sent. Every
 * blocking operation is bounded. We never resend a turn, even on 409/503. */
static int post_wav(char out[DIRECT_ASR_TEXT_MAX+1])
{
    const int64_t deadline=esp_timer_get_time()+UPLOAD_BUDGET_US;
    if(!can_upload(deadline)) return 0;
    char key[37],boundary[48],prefix[480],tail[64],ctype[96]; uint8_t entropy[16];
    esp_fill_random(entropy,sizeof(entropy)); duck_asr_uuid(key,entropy);
    snprintf(boundary,sizeof(boundary),"DuckAudio-%s",key);
    int head=duck_asr_prefix(prefix,sizeof(prefix),boundary);
    int foot=snprintf(tail,sizeof(tail),"\r\n--%s--\r\n",boundary);
    snprintf(ctype,sizeof(ctype),"multipart/form-data; boundary=%s",boundary);
    if(head<=0 || (size_t)head>=sizeof(prefix) || foot<=0 || (size_t)foot>=sizeof(tail)) return 0;
    const size_t auth_cap=strlen(token)+sizeof("Bearer ");
    asr_media_t media={0};
    const esp_http_client_config_t settings={.url=ASR_URL,.method=HTTP_METHOD_POST,.transport_type=HTTP_TRANSPORT_OVER_SSL,
        .crt_bundle_attach=esp_crt_bundle_attach,.timeout_ms=IO_TIMEOUT_MS,.disable_auto_redirect=true,
        .max_authorization_retries=-1,.event_handler=asr_header,.user_data=&media,.buffer_size=1024,.buffer_size_tx=(int)(auth_cap+768)};
    esp_http_client_handle_t c=esp_http_client_init(&settings);
    char *auth=malloc(auth_cap), *body=heap_caps_malloc(BODY_LIMIT+1,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    int status=0;
    if(!c || !auth || !body) goto end;
    snprintf(auth,auth_cap,"Bearer %s",token);
    if(esp_http_client_set_header(c,"Authorization",auth)!=ESP_OK ||
       esp_http_client_set_header(c,"Content-Type",ctype)!=ESP_OK ||
       esp_http_client_set_header(c,"Idempotency-Key",key)!=ESP_OK ||
       esp_http_client_set_header(c,"Accept","application/json")!=ESP_OK) goto end;
    wipe(auth,auth_cap);
    if(!can_upload(deadline) || esp_http_client_open(c,head+(int)DUCK_ASR_WAV_SIZE+foot)!=ESP_OK) goto end;
    if(!send_bytes(c,(const uint8_t *)prefix,(size_t)head,deadline) || !send_bytes(c,wav,DUCK_ASR_WAV_SIZE,deadline) ||
       !send_bytes(c,(const uint8_t *)tail,(size_t)foot,deadline) || !can_upload(deadline)) goto end;
    const int64_t len=esp_http_client_fetch_headers(c);
    if(len<0 || !can_upload(deadline)) goto end;
    status=esp_http_client_get_status_code(c);
    if(status!=200) goto end; /* includes redirects and errors, bodies never logged/followed */
    status=0;
    if(!media.valid || len>(int64_t)BODY_LIMIT) goto end;
    size_t off=0;
    while(off<=BODY_LIMIT && can_upload(deadline)) {
        /* fetch_headers() may already have cached the whole body and marked it
         * complete. Drain the cache before using the complete flag. */
        int k=esp_http_client_read(c,body+off,1);
        if(k<0) goto end;
        if(!k) break;
        off+=(size_t)k;
    }
    if(off<=BODY_LIMIT && can_upload(deadline) && esp_http_client_is_complete_data_received(c) && parse_text(body,off,out)) status=200;
end:
    if(c) esp_http_client_cleanup(c);
    if(auth) { wipe(auth,auth_cap); free(auth); }
    if(body) { wipe(body,BODY_LIMIT+1); free(body); }
    return status;
}
static void upload_worker(void *arg)
{
    if(!arg) ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(CAPTURE_DEADLINE_MS));
    take(); const bool ready=phase==QUEUED && used==DUCK_ASR_SAMPLES && !cancelled && source_up && !playback_hold;
    phase=SENDING; give();
    char text[DIRECT_ASR_TEXT_MAX+1]={0};
    duck_voice_result_t *voice=NULL;
    int status=!ready?0:voice_turn?duck_port_voice_run(&wav,can_upload,direct_voice_exchange,&voice):post_wav(text);
    if(ready && voice_turn) {
        ESP_LOGI("duck.voice", "Voice worker done: HTTP %d, minimum free stack %u bytes",
                 status, (unsigned)uxTaskGetStackHighWaterMark(NULL));
    }
    /* No producer can now write WAV, nor can a new turn begin. The voice
     * transport may already have discarded its WAV after transmitting it. */
    if(wav) {wipe(wav,DUCK_ASR_WAV_SIZE); free(wav);}
    if(!direct_app_ai_active()) status=0;
    take(); wav=NULL; token=NULL; worker=NULL; result_status=(cancelled || interrupted) ? 0 : status;
    if(result_status==200 && !voice_turn) memcpy(result,text,strlen(text)+1);
    voice_result=voice; /* poll discards instead of publishing on cancellation */
    phase=DONE; give(); wipe(text,sizeof(text)); vTaskDelete(NULL);
}

static esp_err_t begin(const char *access_token,bool voice,uint8_t *recording)
{
    if(!voice){
        if(!access_token)return ESP_ERR_INVALID_ARG;
        const size_t len=strnlen(access_token,DUCK_TOKEN_MAX+1);
        if(!len || len>DUCK_TOKEN_MAX)return ESP_ERR_INVALID_ARG;
        for(size_t i=0;i<len;i++)if((unsigned char)access_token[i]<0x21 || (unsigned char)access_token[i]>0x7e)return ESP_ERR_INVALID_ARG;
    }
    if(!lock || !direct_app_ai_active()) return ESP_ERR_INVALID_STATE;
    take();
    if(!source_up || playback_hold || phase!=IDLE) { give(); return ESP_ERR_INVALID_STATE; }
    wav=recording ? recording : heap_caps_malloc(DUCK_ASR_WAV_SIZE,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!wav) { give(); return ESP_ERR_NO_MEM; }
    if(!recording) duck_asr_wav_header(wav);
    used=recording ? DUCK_ASR_SAMPLES : 0;
    drain=recording ? 0 : DUCK_ASR_DRAIN_SAMPLES;
    token=access_token; voice_turn=voice; cancelled=interrupted=false;
    result[0]=0; result_status=0; phase=recording ? QUEUED : ARMED;
    const unsigned stack_bytes=voice ? VOICE_UPLOAD_STACK_BYTES : ASR_UPLOAD_STACK_BYTES;
    if(xTaskCreate(upload_worker,"duck_asr",stack_bytes,recording,3,&worker)!=pdPASS) {
        if(!recording) free(wav);
        wav=NULL; token=NULL; voice_turn=false;
        phase=IDLE; worker=NULL; give();
        ESP_LOGW("duck.voice", "Cannot create upload worker (stack %u bytes)", stack_bytes);
        return ESP_ERR_NO_MEM;
    }
    give();return ESP_OK;
}

esp_err_t direct_asr_begin(const char *edu_access_token)
{
    return begin(edu_access_token,false,NULL);
}

esp_err_t direct_asr_begin_voice(void)
{
    return begin(NULL,true,NULL);
}

esp_err_t direct_asr_begin_voice_wav(uint8_t *recording)
{
    uint8_t header[44];
    duck_asr_wav_header(header);
    if(!recording || memcmp(recording,header,sizeof(header))) return ESP_ERR_INVALID_ARG;
    return begin(NULL,true,recording);
}

bool direct_asr_poll(char *out,size_t capacity,int *http_status)
{
    if(!lock || !out || capacity<DIRECT_ASR_TEXT_MAX+1 || !http_status) return false;
    take();
    if(phase!=DONE || voice_turn) { give(); return false; }
    *http_status=result_status;
    if(result_status==200) memcpy(out,result,strlen(result)+1); else out[0]=0;
    wipe(result,sizeof(result)); phase=IDLE; give();return true;
}

bool direct_asr_poll_voice(duck_voice_result_t **out,int *http_status,bool *was_interrupted)
{
    if(!lock || !out || !http_status || !was_interrupted) return false;
    take();
    if(phase!=DONE || !voice_turn) { give(); return false; }
    duck_voice_result_t *buffer=voice_result;
    *http_status=result_status;
    *was_interrupted=interrupted;
    *out=result_status==200?buffer:NULL;
    voice_result=NULL; voice_turn=false; phase=IDLE; give();
    if(!*out) duck_voice_result_free(buffer);
    return true;
}
