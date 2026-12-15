#pragma once
#include "duck_voice.h"
#include "esp_err.h"

/* The FlashDuck v1 profile has exactly one event and one data line per block.
 * Keep only a single block (JSON plus escaped transcript) in PSRAM. */
#define DUCK_SSE_EVENT_MAX (DUCK_VOICE_JSON_MAX + 6u * DUCK_VOICE_TRANSCRIPT_MAX + 256u)
#define DUCK_SSE_PCM_MAX DUCK_VOICE_PCM_MAX /* Server budget: 180 s of mono 24 kHz S16LE. */
#define DUCK_SSE_BODY_MAX (32u * 1024u * 1024u) /* Streamed; never retained in RAM. */

typedef struct {
    duck_voice_step_t *step;
    duck_voice_metadata_t check;
    void *context;
    bool (*active)(int64_t);
    int64_t deadline;
    bool initial, meta, done, cr, started, no_cache, active_failed;
    esp_err_t push_error;
    size_t used, total_pcm, capacity;
    char event[DUCK_SSE_EVENT_MAX + 1];
} direct_voice_sse_t;

bool direct_voice_sse_feed(direct_voice_sse_t *s, const uint8_t *data, size_t bytes);
/* Always call after feed, including error, timeout, or cancellation. */
bool direct_voice_sse_end(direct_voice_sse_t *s, bool http_complete);
