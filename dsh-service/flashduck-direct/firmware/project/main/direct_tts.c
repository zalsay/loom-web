/* AI-mode playback only: offline wake prompt or explicitly requested speech.
 * No playback at startup, default creds, retries, redirects, loggable audio/text or NVS writes. */
#include "direct_tts.h"
#include "direct_tts_stream.h"
#include "direct_app.h"
#include "direct_barge_audio.h"
#include "direct_voice.h"
#include "duck_port.h"
#include "cJSON.h"
#include "driver/i2s_std.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>

#ifndef ESP_LOGW
#define ESP_LOGW(...) do { } while (0)
#endif

#define TTS_URL "https://pie.meetlife.com.cn/pi-api/api/tts/mimo"
#define TTS_TOKEN_MAX 3072u
#define TTS_WIRE_CAP (8u*1024u*1024u)
#define TTS_DEADLINE_US INT64_C(90000000)
#define PROMPT_DEADLINE_US INT64_C(3500000)
#define VOLUME_PROMPT_DEADLINE_US INT64_C(5500000)
#define TX_DMA_COUNT 6
#define TX_DMA_FRAMES 120

enum {
    VOLUME_MIN = 5, VOLUME_MAX = 95, VOLUME_STEP = 10, VOLUME_DEFAULT = 55,
    VOLUME_PROMPT_MIN = 25,
    PROMPT_WAKE = 0, PROMPT_PAIRING = 1, /* Both below VOLUME_MIN. */
    VOLUME_LEVELS = (VOLUME_MAX - VOLUME_MIN) / VOLUME_STEP + 1,
    VOLUME_PROMPT_MAX_FRAMES = 3 * 16000,
};
extern const uint8_t _binary_direct_volume_prompts_pcm_start[];
extern const uint8_t _binary_direct_volume_prompts_pcm_end[];
/* Voice task is the sole writer; playback tasks read this shared level. */
static atomic_int volume = ATOMIC_VAR_INIT(VOLUME_DEFAULT);

unsigned direct_tts_adjust_volume(bool increase)
{
    int value = atomic_load(&volume) + (increase ? VOLUME_STEP : -VOLUME_STEP);
    if (value > VOLUME_MAX) value = VOLUME_MAX;
    if (value < VOLUME_MIN) value = VOLUME_MIN;
    atomic_store(&volume, value);
    return (unsigned)value;
}

static const int16_t prompt_wo_zai[]={
#include "direct_prompt_wo_zai.inc"
};
_Static_assert(sizeof(prompt_wo_zai)>0 && sizeof(prompt_wo_zai)<=16000*sizeof(int16_t),
               "Local wake prompt must fit in one second at 16 kHz");

static const int16_t prompt_pairing[]={
#include "direct_prompt_pairing.inc"
};
_Static_assert(sizeof(prompt_pairing)>0 && sizeof(prompt_pairing)<=32000*sizeof(int16_t),
               "Local pairing prompt must fit in two seconds at 16 kHz");

/* All playback shares one hardware slot; the owner can consume only its result. */
enum { IDLE, RUNNING, FINISHED, PROMPT_RUNNING, PROMPT_FINISHED,
       REPLY_RUNNING, REPLY_STOPPING, REPLY_FINISHED, STREAM_RUNNING, STREAM_STOPPING };
static atomic_int stage=ATOMIC_VAR_INIT(IDLE);
static atomic_bool playing_pcm;
static esp_err_t prompt_result, reply_pcm_result;
static bool reply_pcm_stopped;
static const char *token; /* stable owner for this boot, never shared with model request */
static char *text_copy;
static esp_err_t result;
static int http_status;

typedef struct {
    i2s_chan_handle_t tx;
    bool enabled, duplex, content_type_seen, sse, bad_headers, pcm_started, cleanup_failed;
    int64_t until;
    bool (*running)(int64_t);
    int32_t gain_q16;
} playback_t;

static bool active(const playback_t *p)
{
    return direct_app_ai_active() && esp_timer_get_time()<p->until && (!p->running || p->running(p->until));
}

/* Flashduck/firmware/voice @ 9d4316e3, CAM config.h:80-88,
 * flashduck_robot.cc:399-411; no_audio_codec.cc:19-75,218-239.
 * The official CAM output uses the SAME clock pair as MIC (16 kHz Philips,
 * left 32-bit slots). The simplex path waits for RX teardown; AI duplex
 * uses the same pins through the voice worker. */
static int32_t speaker_gain(unsigned level)
{
    /* Squared curve. At 95% the Q16 gain is still below unity, so even
     * full-scale signed PCM16 fits in the signed 32-bit output slot. */
    return (int32_t)((65536u*level*level)/10000u);
}

static esp_err_t acquire_tx(playback_t *p)
{
    /* Snapshot the level once per playback. */
    p->gain_q16=speaker_gain((unsigned)atomic_load(&volume));
#ifdef WOODEN_DOG_CONNECTED
    /* I2S0 belongs to PDM RX. TX supplies its own clocks even without an amp. */
    i2s_chan_config_t ch=I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1,I2S_ROLE_MASTER);
#else
    i2s_chan_config_t ch=I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0,I2S_ROLE_MASTER);
#endif
    ch.dma_desc_num=TX_DMA_COUNT;
    ch.dma_frame_num=TX_DMA_FRAMES;
    ch.auto_clear_after_cb=true;  /* silence if network stalls; do not replay old DMA buffers */
    esp_err_t e=i2s_new_channel(&ch,&p->tx,NULL);
    if(e!=ESP_OK)return e;
    i2s_std_config_t std={
        .clk_cfg=I2S_STD_CLK_DEFAULT_CONFIG(16000),
        .slot_cfg=I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT,I2S_SLOT_MODE_MONO),
#ifdef WOODEN_DOG_CONNECTED
        /* Keep the SD slot empty. GPIO2 is the onboard LED, not audio. */
        .gpio_cfg={.mclk=I2S_GPIO_UNUSED,.bclk=GPIO_NUM_41,.ws=GPIO_NUM_1,
                   .dout=GPIO_NUM_38,.din=I2S_GPIO_UNUSED},
#else
        .gpio_cfg={.mclk=I2S_GPIO_UNUSED,.bclk=GPIO_NUM_42,.ws=GPIO_NUM_40,
                   .dout=GPIO_NUM_39,.din=I2S_GPIO_UNUSED},
#endif
    };
    std.slot_cfg.slot_mask=I2S_STD_SLOT_LEFT;
    return i2s_channel_init_std_mode(p->tx,&std);
}

bool direct_tts_playing_pcm(void)
{
    return atomic_load(&playing_pcm);
}

static void mark_pcm_started(playback_t *p)
{
    if (!p->pcm_started) {
        p->pcm_started = true;
        atomic_store(&playing_pcm, true);
    }
}

static esp_err_t speaker(void *ctx,const int16_t *mono,size_t n)
{
    playback_t *p=ctx;
    if(!active(p))return ESP_ERR_INVALID_STATE;
    if(!n)return ESP_OK;
    if(p->duplex){
        const esp_err_t e=direct_barge_audio_write(mono,n,p->gain_q16);
        if(e==ESP_OK)mark_pcm_started(p);
        return e;
    }
    if(!p->enabled){
        esp_err_t e=i2s_channel_enable(p->tx);
        if(e!=ESP_OK)return e;
        p->enabled=true;
    }
    int32_t words[TX_DMA_FRAMES];
    while(n){
        size_t take=n>TX_DMA_FRAMES?TX_DMA_FRAMES:n;
        for(size_t i=0;i<take;i++)words[i]=(int32_t)mono[i]*p->gain_q16;
        size_t sent=0; esp_err_t e=i2s_channel_write(p->tx,words,take*sizeof(*words),&sent,160);
        if(sent)mark_pcm_started(p);
        if(e!=ESP_OK || sent!=take*sizeof(*words)){
            ESP_LOGW("duck.voice", "I2S write failed err=%d sent=%u expected=%u",
                     (int)e, (unsigned)sent, (unsigned)(take*sizeof(*words)));
            return e==ESP_OK?ESP_FAIL:e;
        }
        if(!active(p))return ESP_ERR_INVALID_STATE;
        mono+=take;n-=take;
    }
    return ESP_OK;
}

static esp_err_t drain_tx(playback_t *p)
{
    static const int16_t silence[TX_DMA_FRAMES];
    if(!p->enabled)return ESP_ERR_INVALID_RESPONSE;
    /* Advance beyond the entire DMA ring before disabling: a successful write
     * only means queued, not clocked out. No arbitrary sleep or stale replay. */
    for(int i=0;i<TX_DMA_COUNT+2;i++){
        esp_err_t e=speaker(p,silence,TX_DMA_FRAMES);
        if(e!=ESP_OK)return e;
    }
    return ESP_OK;
}

static bool mime_sse(const char *v)
{
    if(!v)return false;
    while(*v==' '||*v=='\t')v++;
    const char *end=v+strlen(v);while(end>v&&(end[-1]==' '||end[-1]=='\t'))end--;
    const char *semi=strchr(v,';');const char *type_end=semi?semi:end;
    while(type_end>v&&(type_end[-1]==' '||type_end[-1]=='\t'))type_end--;
    if(type_end-v!=17||strncasecmp(v,"text/event-stream",17))return false;
    if(!semi)return true;
    v=semi+1;while(v<end&&(*v==' '||*v=='\t'))v++;
    return (end-v==13&&!strncasecmp(v,"charset=utf-8",13)) || (end-v==15&&!strncasecmp(v,"charset=\"utf-8\"",15));
}

static esp_err_t on_header(esp_http_client_event_t *ev)
{
    if(ev->event_id==HTTP_EVENT_ON_HEADER && ev->header_key && ev->header_value){
        playback_t *p=ev->user_data;
        if(!strcasecmp(ev->header_key,"Content-Type")){
            if(p->content_type_seen)p->bad_headers=true;
            p->content_type_seen=true;p->sse=mime_sse(ev->header_value);
        } else if(!strcasecmp(ev->header_key,"Content-Encoding")&&strcasecmp(ev->header_value,"identity")){
            p->bad_headers=true;
        }
    }
    return ESP_OK;
}

static esp_err_t send_once(playback_t *p,duck_tts_stream_t *s,const char *body)
{
    const esp_http_client_config_t config={.url=TTS_URL,.method=HTTP_METHOD_POST,.timeout_ms=8000,
        .disable_auto_redirect=true,.max_authorization_retries=-1,.transport_type=HTTP_TRANSPORT_OVER_SSL,
        .crt_bundle_attach=esp_crt_bundle_attach,.buffer_size=2048,.buffer_size_tx=4096,
        .event_handler=on_header,.user_data=p};
    size_t tlen=strlen(token);
    char *auth=malloc(tlen+8);if(!auth)return ESP_ERR_NO_MEM;
    memcpy(auth,"Bearer ",7);memcpy(auth+7,token,tlen+1);
    esp_http_client_handle_t c=esp_http_client_init(&config);
    esp_err_t e=c?esp_http_client_set_header(c,"Authorization",auth):ESP_ERR_NO_MEM;
    volatile char *wipe=auth;for(size_t i=0;i<tlen+8;i++)wipe[i]=0;
    free(auth);
    if(e==ESP_OK)e=esp_http_client_set_header(c,"Content-Type","application/json");
    if(e==ESP_OK)e=esp_http_client_set_header(c,"Accept","text/event-stream");
    size_t n=strlen(body),off=0;
    if(!active(p))e=ESP_ERR_INVALID_STATE;
    if(e==ESP_OK)e=esp_http_client_open(c,(int)n);
    while(e==ESP_OK && off<n){
        if(!active(p)){e=ESP_ERR_INVALID_STATE;break;}
        int w=esp_http_client_write(c,body+off,(int)(n-off));
        if(w<=0||(size_t)w>n-off)e=ESP_FAIL;else off+=(size_t)w;
    }
    if(e==ESP_OK){
        int64_t length=esp_http_client_fetch_headers(c);
        http_status=esp_http_client_get_status_code(c);
        if(length<0 || length>TTS_WIRE_CAP || http_status!=200 || !p->sse || p->bad_headers)e=ESP_ERR_INVALID_RESPONSE;
    }
    char chunk[1536];size_t wire=0;
    while(e==ESP_OK && !s->done){
        if(!active(p)){e=ESP_ERR_TIMEOUT;break;}
        int got=esp_http_client_read(c,chunk,sizeof(chunk));
        if(got<0){e=ESP_FAIL;break;}
        if(!got){
            e=esp_http_client_is_complete_data_received(c)?duck_tts_stream_finish(s):ESP_ERR_INVALID_RESPONSE;
            break;
        }
        if((size_t)got>sizeof(chunk) || (size_t)got>TTS_WIRE_CAP-wire){e=ESP_ERR_INVALID_SIZE;break;}
        wire+=(size_t)got;
        e=duck_tts_stream_feed(s,chunk,(size_t)got);
    }
    if(c)esp_http_client_cleanup(c);
    return e;
}

static esp_err_t finish_playback(playback_t *p,bool paused,esp_err_t e)
{
    if(p->duplex){
        if(e==ESP_OK)e=active(p)?direct_barge_audio_drain():ESP_ERR_INVALID_STATE;
        direct_voice_resume_after_playback(); /* Last duplex access, even after interruption. */
        atomic_store(&playing_pcm, false);
        return e;
    }
    if(e==ESP_OK)e=drain_tx(p);
    if(p->enabled){
        esp_err_t stop=i2s_channel_disable(p->tx);
        if(stop!=ESP_OK){e=stop;p->cleanup_failed=true;}
    }
    if(p->tx){
        esp_err_t cleanup=i2s_del_channel(p->tx);
        if(cleanup!=ESP_OK){
            /* Never restart RX over a channel whose ownership is uncertain.
             * BOOT/normal restart remain independent hardware recovery paths. */
            e=cleanup;paused=false;p->cleanup_failed=true;
        }
    }
    atomic_store(&playing_pcm, false);
    if(paused)direct_voice_resume_after_playback();
    return e;
}

static bool reply_running(int64_t until)
{
    (void)until;
    return atomic_load(&stage)==REPLY_RUNNING;
}

static void reply_pcm_worker(void *arg)
{
    const duck_voice_clip_t *clip=arg;
    /* Live SSE may last 180 s; only the bounded PSRAM ring is retained. */
    playback_t player={.until=esp_timer_get_time()+INT64_C(30000000),.running=reply_running};
    esp_err_t e=active(&player)?direct_voice_pause_for_playback(false,NULL):ESP_ERR_INVALID_STATE;
    const bool paused=e==ESP_OK;
    if(e==ESP_OK)e=active(&player)?acquire_tx(&player):ESP_ERR_INVALID_STATE;
    if(e==ESP_OK){
        duck_tts_stream_t pcm;
        duck_tts_stream_init(&pcm,NULL,speaker,&player);
        e=duck_tts_pcm_feed_raw(&pcm,clip->data,clip->bytes,DUCK_VOICE_PCM_MAX);
        if(e==ESP_OK)e=duck_tts_pcm_finish(&pcm);
    }
    reply_pcm_result=finish_playback(&player,paused,e);
    reply_pcm_stopped=false;
    int running=REPLY_RUNNING;
    if(!atomic_compare_exchange_strong(&stage,&running,REPLY_FINISHED)){
        /* A canceled in-flight write is not a turn failure. A failed TX
         * teardown is: ownership may not have returned to the microphone. */
        reply_pcm_stopped=true;
        if(!player.cleanup_failed)reply_pcm_result=ESP_OK;
        atomic_store(&stage,REPLY_FINISHED);
    }
    vTaskDelete(NULL);
}

esp_err_t direct_tts_begin_reply_pcm(const duck_voice_clip_t *clip)
{
    if(!clip || !clip->data || !clip->bytes || clip->bytes>DUCK_VOICE_PCM_MAX || (clip->bytes&1u))
        return ESP_ERR_INVALID_ARG;
    if(!direct_app_ai_active())return ESP_ERR_INVALID_STATE;
    int idle=IDLE;
    if(!atomic_compare_exchange_strong(&stage,&idle,REPLY_RUNNING))return ESP_ERR_INVALID_STATE;
    if(xTaskCreate(reply_pcm_worker,"duck_reply_tx",4096,(void *)clip,3,NULL)==pdPASS)return ESP_OK;
    atomic_store(&stage,IDLE);return ESP_ERR_NO_MEM;
}

bool direct_tts_interrupt_reply_pcm(void)
{
    int running=REPLY_RUNNING;
    if(atomic_compare_exchange_strong(&stage,&running,REPLY_STOPPING) || running==REPLY_STOPPING)return true;
    running=STREAM_RUNNING;
    return atomic_compare_exchange_strong(&stage,&running,STREAM_STOPPING) || running==STREAM_STOPPING;
}

bool direct_tts_poll_reply_pcm(esp_err_t *out,bool *interrupted)
{
    if(!out || !interrupted || atomic_load(&stage)!=REPLY_FINISHED)return false;
    *out=reply_pcm_result;
    *interrupted=reply_pcm_stopped;
    atomic_store(&stage,IDLE);
    return true;
}

static esp_err_t play_volume_prompt(playback_t *player,unsigned level)
{
    const uint8_t *pack=_binary_direct_volume_prompts_pcm_start;
    const size_t size=(uintptr_t)_binary_direct_volume_prompts_pcm_end-(uintptr_t)pack;
    const unsigned selected=(level-VOLUME_MIN)/VOLUME_STEP;
    size_t offset=2u*VOLUME_LEVELS;
    if(size<offset)return ESP_ERR_INVALID_SIZE;
    for(unsigned i=0;i<=selected;i++){
        size_t frames=pack[2*i]+((unsigned)pack[2*i+1]<<8);
        if(!frames || frames>VOLUME_PROMPT_MAX_FRAMES || 2*frames>size-offset)return ESP_ERR_INVALID_SIZE;
        if(i!=selected){offset+=2*frames;continue;}
        /* A quiet setting (especially 5%) should not make this confirmation
         * inaudible. Only this announcement has a floor; other audio has none. */
        player->gain_q16=speaker_gain(level<VOLUME_PROMPT_MIN?VOLUME_PROMPT_MIN:level);
        while(frames){
            int16_t pcm[TX_DMA_FRAMES];
            size_t take=frames<TX_DMA_FRAMES?frames:TX_DMA_FRAMES;
            /* The binary symbol is not guaranteed aligned. ESP32-S3 is LE. */
            memcpy(pcm,pack+offset,2*take);
            esp_err_t e=speaker(player,pcm,take);
            if(e!=ESP_OK)return e;
            offset+=2*take;frames-=take;
        }
        return ESP_OK;
    }
    return ESP_ERR_INVALID_ARG;
}

static void prompt_worker(void *arg)
{
    const unsigned prompt=(unsigned)(uintptr_t)arg;
    const bool is_volume=prompt>=VOLUME_MIN;
    playback_t player={.until=esp_timer_get_time()+(is_volume?VOLUME_PROMPT_DEADLINE_US:PROMPT_DEADLINE_US)};
    esp_err_t e=direct_voice_pause_for_playback(false,NULL);
    const bool paused=e==ESP_OK;
    if(e==ESP_OK)e=acquire_tx(&player);
    if(e==ESP_OK){
        if(is_volume)e=play_volume_prompt(&player,prompt);
        else if(prompt==PROMPT_PAIRING)e=speaker(&player,prompt_pairing,sizeof(prompt_pairing)/sizeof(prompt_pairing[0]));
        else e=speaker(&player,prompt_wo_zai,sizeof(prompt_wo_zai)/sizeof(prompt_wo_zai[0]));
    }
    prompt_result=finish_playback(&player,paused,e);
    atomic_store(&stage,PROMPT_FINISHED);
    vTaskDelete(NULL);
}

static void worker(void *unused)
{
    (void)unused;
    playback_t player={.until=esp_timer_get_time()+TTS_DEADLINE_US};
    char *event=heap_caps_malloc(DUCK_TTS_EVENT_CAP+1,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    cJSON *req=cJSON_CreateObject();
    char *body=req && cJSON_AddStringToObject(req,"text",text_copy)?cJSON_PrintUnformatted(req):NULL;
    cJSON_Delete(req);
    free(text_copy);text_copy=NULL;
    esp_err_t e=body && event?direct_voice_pause_for_playback(false,NULL):ESP_ERR_NO_MEM;
    const bool paused=e==ESP_OK;
    if(e==ESP_OK)e=acquire_tx(&player);
    if(e==ESP_OK){
        duck_tts_stream_t stream;
        duck_tts_stream_init(&stream,event,speaker,&player);
        e=send_once(&player,&stream,body);
    }
    e=finish_playback(&player,paused,e);
    free(event);cJSON_free(body);token=NULL;
    result=e;
    atomic_store(&stage,FINISHED);
    vTaskDelete(NULL);
}

esp_err_t direct_tts_begin(const char *edu_access_token,const char *text)
{
    if(!edu_access_token || !duck_port_text_valid(text,DUCK_REPLY_MAX,true))return ESP_ERR_INVALID_ARG;
    size_t n=strnlen(edu_access_token,TTS_TOKEN_MAX+1);
    if(!n||n>TTS_TOKEN_MAX)return ESP_ERR_INVALID_ARG;
    for(size_t i=0;i<n;i++)if((unsigned char)edu_access_token[i]<33||(unsigned char)edu_access_token[i]>126)return ESP_ERR_INVALID_ARG;
    if(strspn(text," \n\t")==strlen(text))return ESP_ERR_INVALID_ARG;
    if(!direct_app_ai_active())return ESP_ERR_INVALID_STATE;
    int idle=IDLE;
    if(!atomic_compare_exchange_strong(&stage,&idle,RUNNING))return ESP_ERR_INVALID_STATE;
    text_copy=strdup(text);token=edu_access_token;http_status=0;
    if(text_copy && xTaskCreate(worker,"duck_tts",10240,NULL,3,NULL)==pdPASS)return ESP_OK;
    free(text_copy);text_copy=NULL;token=NULL;atomic_store(&stage,IDLE);return ESP_ERR_NO_MEM;
}

struct direct_tts_voice_player { playback_t hw; };
static direct_tts_voice_player_t voice_player;

direct_tts_voice_player_t *direct_tts_voice_begin(int64_t deadline,bool (*running)(int64_t))
{
    int idle=IDLE;
    if(!running || !running(deadline) || !atomic_compare_exchange_strong(&stage,&idle,RUNNING))return NULL;
    voice_player.hw=(playback_t){.until=deadline,.running=running};
    playback_t *p=&voice_player.hw;
#ifdef WOODEN_DOG_CONNECTED
    esp_err_t e=direct_voice_pause_for_playback(true,NULL); /* Never request CAM duplex. */
#else
    esp_err_t e=direct_voice_pause_for_playback(true,&p->duplex);
#endif
    if(e==ESP_OK){
        if(!active(p))e=ESP_ERR_INVALID_STATE;
        else if(p->duplex)p->gain_q16=speaker_gain((unsigned)atomic_load(&volume));
        else e=acquire_tx(p);
        if(e==ESP_OK)return &voice_player;
        (void)finish_playback(&voice_player.hw,true,e);
    }
    atomic_store(&stage,IDLE);
    return NULL;
}

esp_err_t direct_tts_voice_write(direct_tts_voice_player_t *p,const int16_t *pcm,size_t samples)
{
    return speaker(&p->hw,pcm,samples);
}

unsigned direct_tts_voice_dma_us(const direct_tts_voice_player_t *p)
{
    return p->hw.duplex ? direct_barge_audio_dma_us() : TX_DMA_COUNT * TX_DMA_FRAMES * 1000000u / 16000u;
}

esp_err_t direct_tts_voice_finish(direct_tts_voice_player_t *p,bool success)
{
    esp_err_t e=finish_playback(&p->hw,true,success?ESP_OK:ESP_FAIL);
    atomic_store(&stage,IDLE);
    return e;
}

/* One TLS producer, one clocked I2S consumer. Absolute byte counters are
 * bounded by the turn limit. Publish a write only after copying; release
 * the reader's span only after the resampler has finished using it. */
enum { PCM_BYTES_MS=48, PCM_RING=2000*PCM_BYTES_MS, PCM_START=320*PCM_BYTES_MS,
       PCM_BATCH=30*PCM_BYTES_MS, DMA_US=TX_DMA_COUNT*TX_DMA_FRAMES*1000000/16000 };
static struct {
    playback_t player;
    duck_tts_stream_t pcm;
    bool (*running)(int64_t);
    bool owned, paused, worker;
    uint8_t *ring;
    atomic_uint written, read;
    atomic_bool eof, aborting, exited;
    esp_err_t error;
    unsigned refills, max_gap_ms, start_ms;
    int64_t first_us;
} live;

static bool stream_running(int64_t until)
{
    return atomic_load(&stage)==STREAM_RUNNING && !atomic_load(&live.aborting) && live.running(until);
}

static void stream_tx(void *unused)
{
    (void)unused;
    bool priming=true;
    int64_t empty_since=0;
    esp_err_t e=ESP_ERR_INVALID_STATE;
    while(active(&live.player)){
        /* Observe EOF before the final byte count, never the reverse. */
        const bool eof=atomic_load(&live.eof);
        const unsigned pos=atomic_load(&live.read), available=atomic_load(&live.written)-pos;
        if(!available && eof){ e=duck_tts_pcm_finish(&live.pcm); break; }
        if(!eof && available<(priming?PCM_START:1u)){
            const int64_t now=esp_timer_get_time();
            if(!priming && !empty_since)empty_since=now;
            if(!priming && now-empty_since>=DMA_US)priming=true;
            vTaskDelay(1);
            continue;
        }
        if(!pos)live.start_ms=(unsigned)((esp_timer_get_time()-live.first_us)/1000);
        if(empty_since){
            const unsigned gap=(unsigned)((esp_timer_get_time()-empty_since)/1000);
            if(gap>live.max_gap_ms)live.max_gap_ms=gap;
            if(priming)++live.refills; /* only count gaps followed by more audio */
            empty_since=0;
        }
        priming=false;
        const unsigned index=pos%PCM_RING;
        unsigned n=available<PCM_BATCH?available:PCM_BATCH;
        if(n>PCM_RING-index)n=PCM_RING-index;
        e=duck_tts_pcm_feed_raw(&live.pcm,live.ring+index,n,DUCK_VOICE_PCM_MAX);
        if(e!=ESP_OK)break;
        atomic_store(&live.read,pos+n);
        e=ESP_ERR_INVALID_STATE; /* cancellation before clean EOF */
    }
    live.error=e;
    const bool app = direct_app_ai_active();
    const bool before_deadline = esp_timer_get_time() < live.player.until;
    if (!app || !before_deadline)
        ESP_LOGW("duck.voice", "SSE stream active=false app=%d before_deadline=%d deadline_us=%lld",
                 app, before_deadline, (long long)live.player.until);
    ESP_LOGW("duck.voice", "SSE TX worker exit err=%d read=%u written=%u eof=%d app=%d before_deadline=%d",
             (int)e, (unsigned)atomic_load(&live.read), (unsigned)atomic_load(&live.written),
             atomic_load(&live.eof), app, before_deadline);
    atomic_store(&live.exited,true); /* no more access to live or the channel */
    vTaskDelete(NULL);
}

esp_err_t direct_tts_stream_push(const uint8_t *pcm,size_t bytes,int64_t deadline,bool (*running)(int64_t))
{
    if(!pcm || !bytes || (bytes&1) || bytes>3072)return ESP_ERR_INVALID_ARG;
    if(!running || !running(deadline)){
        ESP_LOGW("duck.voice", "SSE stream active=false app=%d before_deadline=%d running=%d deadline_us=%lld",
                 direct_app_ai_active(), esp_timer_get_time() < deadline, running != NULL,
                 (long long)deadline);
        return ESP_ERR_INVALID_STATE;
    }
    if(!live.owned){
        int idle=IDLE;
        if(!atomic_compare_exchange_strong(&stage,&idle,STREAM_RUNNING))return ESP_ERR_INVALID_STATE;
        live.owned=true;
        live.first_us=esp_timer_get_time();
        live.running=running;
        live.player=(playback_t){.until=deadline,.running=stream_running};
        live.ring=heap_caps_malloc(PCM_RING,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
        if(!live.ring)return ESP_ERR_NO_MEM;
        esp_err_t e=direct_voice_pause_for_playback(true,NULL);
        if(e!=ESP_OK)return e;
        live.paused=true;
        if(atomic_load(&stage)==STREAM_STOPPING)return ESP_OK;
        e=acquire_tx(&live.player);
        if(e!=ESP_OK)return e;
        duck_tts_stream_init(&live.pcm,NULL,speaker,&live.player);
        if(xTaskCreate(stream_tx,"duck_sse_tx",4096,NULL,4,NULL)!=pdPASS)return ESP_ERR_NO_MEM;
        live.worker=true;
    }
    const unsigned pos=atomic_load(&live.written);
    if(bytes>DUCK_VOICE_PCM_MAX-pos)return ESP_ERR_INVALID_SIZE;
    for(;;){
        if(atomic_load(&stage)==STREAM_STOPPING)return ESP_OK;
        if(atomic_load(&live.exited) || !active(&live.player)){
            ESP_LOGW("duck.voice", "SSE push stopped exited=%d app=%d before_deadline=%d deadline_us=%lld",
                     atomic_load(&live.exited), direct_app_ai_active(),
                     esp_timer_get_time() < live.player.until, (long long)live.player.until);
            return atomic_load(&stage)==STREAM_STOPPING ? ESP_OK : ESP_ERR_INVALID_STATE;
        }
        if(pos-atomic_load(&live.read)+bytes<=PCM_RING)break;
        vTaskDelay(1); /* bounded backpressure, never drop speech */
    }
    const unsigned index=pos%PCM_RING;
    const size_t first=bytes<PCM_RING-index?bytes:PCM_RING-index;
    memcpy(live.ring+index,pcm,first);
    if(bytes>first)memcpy(live.ring,pcm+first,bytes-first);
    atomic_store(&live.written,pos+bytes);
    return ESP_OK;
}

esp_err_t direct_tts_stream_end(bool success,bool *stopped)
{
    *stopped=false;
    if(!live.owned)return ESP_ERR_INVALID_STATE;
    if(success)atomic_store(&live.eof,true);
    else atomic_store(&live.aborting,true);
    while(live.worker && !atomic_load(&live.exited))vTaskDelay(1);
    const bool requested_stop=atomic_load(&stage)==STREAM_STOPPING;
    esp_err_t e=success && live.worker && !requested_stop ? live.error : ESP_FAIL;
    e=finish_playback(&live.player,live.paused,e);
    const bool cleanup_failed=live.player.cleanup_failed;
    ESP_LOGI("duck.voice","SSE playout: pcm_ms=%u start_ms=%u refills=%u max_wait_ms=%u",
             atomic_load(&live.read)/PCM_BYTES_MS,live.start_ms,live.refills,live.max_gap_ms);
    if(live.ring){duck_voice_wipe(live.ring,PCM_RING);free(live.ring);}
    duck_voice_wipe(&live,sizeof(live));
    *stopped=atomic_exchange(&stage,IDLE)==STREAM_STOPPING;
    if(success && *stopped && !cleanup_failed && (requested_stop || e==ESP_ERR_INVALID_STATE))return ESP_OK;
    return e;
}

static esp_err_t begin_prompt(unsigned level)
{
    if(!direct_app_ai_active())return ESP_ERR_INVALID_STATE;
    int idle=IDLE;
    if(!atomic_compare_exchange_strong(&stage,&idle,PROMPT_RUNNING))return ESP_ERR_INVALID_STATE;
    if(xTaskCreate(prompt_worker,"duck_prompt_tx",4096,(void *)(uintptr_t)level,3,NULL)==pdPASS)return ESP_OK;
    atomic_store(&stage,IDLE);return ESP_ERR_NO_MEM;
}

esp_err_t direct_tts_begin_prompt(void)
{
    return begin_prompt(PROMPT_WAKE);
}

esp_err_t direct_tts_begin_pairing_prompt(void)
{
    return begin_prompt(PROMPT_PAIRING);
}

esp_err_t direct_tts_begin_volume_prompt(unsigned level)
{
    if(level<VOLUME_MIN || level>VOLUME_MAX || (level-VOLUME_MIN)%VOLUME_STEP)return ESP_ERR_INVALID_ARG;
    return begin_prompt(level);
}

bool direct_tts_poll_prompt(esp_err_t *value)
{
    if(!value)return false;
    int done=PROMPT_FINISHED;
    if(!atomic_compare_exchange_strong(&stage,&done,PROMPT_RUNNING))return false;
    *value=prompt_result;atomic_store(&stage,IDLE);return true;
}

bool direct_tts_busy(void)
{
    const int phase=atomic_load(&stage);
    return phase==RUNNING || phase==PROMPT_RUNNING || phase==STREAM_RUNNING || phase==STREAM_STOPPING;
}

bool direct_tts_poll(esp_err_t *value,int *status)
{
    if(!value || !status)return false;
    /* Claim FINISHED before reading the published result; begin cannot reuse
     * this slot until the caller has both fields. */
    int done=FINISHED;
    if(!atomic_compare_exchange_strong(&stage,&done,RUNNING))return false;
    *value=result;*status=http_status;atomic_store(&stage,IDLE);return true;
}
