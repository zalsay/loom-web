#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "duck_port.h"

#define DUCK_VOICE_JSON_MAX 16384u
#define DUCK_VOICE_TRANSCRIPT_MAX DUCK_USB_TEXT_MAX
#define DUCK_VOICE_CONT_LEN 64u
#define DUCK_VOICE_PCM_MAX 14400000u /* 180 s at 24 kHz mono PCM16; SSE streams, never buffers this whole clip. */
/* Select exactly one response transport before issuing a paid request. */
#ifdef FLASHDUCK_VOICE_DR01
#define DUCK_VOICE_ACCEPT "application/octet-stream"
#else
#define DUCK_VOICE_ACCEPT "text/event-stream; profile=flashduck-voice-v1"
#endif

typedef enum { DUCK_BUFFERED, DUCK_STREAM_PLAYED, DUCK_STREAM_STOPPED } duck_playout_t;

typedef struct {
    size_t user_len, assistant_len;
    char user[DUCK_USB_TEXT_MAX+1], assistant[DUCK_REPLY_MAX+1];
} duck_voice_pair_t;

/* Owned, bounded 24 kHz mono S16LE in PSRAM. The transport hands off only
 * complete clips; tool steps don't carry one. */
typedef struct {
    uint8_t *data;
    size_t bytes;
} duck_voice_clip_t;

typedef struct {
    duck_voice_pair_t text;
    duck_voice_clip_t clip;
    duck_playout_t playout;
} duck_voice_result_t;

typedef struct {
    char transcript[DUCK_VOICE_TRANSCRIPT_MAX+1];
    char continuation[DUCK_VOICE_CONT_LEN+1];
    duck_voice_clip_t clip;
    duck_playout_t playout;
} duck_voice_step_t;

typedef bool (*duck_voice_metadata_t)(void *context, const char *json, const duck_voice_step_t *step);

/* Initial step: *wav is a fixed-size capture and continuation is NULL. The
 * transport wipes/frees WAV once sent and sets *wav to NULL. Later: only the
 * continuation token is sent. A 200 requires accepted metadata and a complete
 * response. DR01 needs a complete clip for playback. SSE plays inline; its
 * optional complete clip is for local replay only, never a second playback. */
typedef int (*duck_voice_exchange_t)(const char *board_key_hex, const char *base_json,
                                     const char *continuation, uint8_t **wav,
                                     bool (*active)(int64_t), int64_t deadline, duck_voice_step_t *step,
                                     duck_voice_metadata_t check, void *context);

/* USB dispatcher holds the single conversation slot from before capture until
 * playback finishes. NULL finish aborts; successful pair writes are atomic. */
bool duck_port_voice_claim(void);
bool duck_port_voice_finish(const duck_voice_pair_t *pair);
esp_err_t duck_port_voice_history(char *buf, size_t size);
int duck_port_voice_run(uint8_t **wav, bool (*active)(int64_t),
                        duck_voice_exchange_t exchange, duck_voice_result_t **out);

static inline void duck_voice_wipe(void *buf, size_t n)
{
    volatile uint8_t *p=buf;
    while(n--) *p++=0;
}

static inline void duck_voice_clip_clear(duck_voice_clip_t *clip)
{
    if(clip->data){duck_voice_wipe(clip->data,clip->bytes);free(clip->data);}
    *clip=(duck_voice_clip_t){0};
}

static inline void duck_voice_result_free(duck_voice_result_t *result)
{
    if(result){duck_voice_clip_clear(&result->clip);duck_voice_wipe(result,sizeof(*result));free(result);}
}

static inline void duck_voice_step_clear(duck_voice_step_t *step)
{
    duck_voice_clip_clear(&step->clip);
    duck_voice_wipe(step,sizeof(*step));
}

static inline bool duck_voice_token_valid(const char *value)
{
    if(!value)return false;
    for(size_t i=0;i<DUCK_VOICE_CONT_LEN;i++){
        const char c=value[i];
        if(!((c>='0' && c<='9') || (c>='a' && c<='f')))return false;
    }
    return value[DUCK_VOICE_CONT_LEN]==0;
}

/* Same fixed, certificate-verified provider destination for text and voice. */
#define DUCK_RESPONSES_HOST "pie.meetlife.com.cn"
#define DUCK_RESPONSES_PATH "/model-request/v1/responses"
#define DUCK_RESPONSES_URL "https://" DUCK_RESPONSES_HOST DUCK_RESPONSES_PATH
#define DUCK_RESPONSES_REQUEST_MAX 24576u
#define DUCK_VOICE_REQUEST_MAX (64u*1024u)
#define DUCK_VOICE_STEP_BUDGET_US INT64_C(240000000) /* 180 s audio plus network/setup margin. */
#define DUCK_VOICE_MAX_STEPS 3
#define DUCK_VOICE_TURN_BUDGET_US (DUCK_VOICE_STEP_BUDGET_US * DUCK_VOICE_MAX_STEPS)
