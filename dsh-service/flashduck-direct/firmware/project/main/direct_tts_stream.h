#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

/* One SSE event only in PSRAM (never retain the whole recording). The live
 * transport accepts 180 s per final step; the bounded ring handles playback,
 * while replay caching is best-effort and may be disabled under PSRAM pressure. */
#define DUCK_TTS_EVENT_CAP (128u * 1024u)
#define DUCK_TTS_PCM_CAP (24000u * 2u * 180u) /* 180 s; audio is still consumed incrementally. */
typedef esp_err_t (*duck_tts_write16_fn)(void *context,const int16_t *mono,size_t samples);
typedef struct {
    char *event;                     /* caller supplies DUCK_TTS_EVENT_CAP + 1 */
    size_t used, line_start, total_pcm, buffered;
    bool skip_lf, done, failed, odd;
    uint8_t low;
    unsigned phase;
    int16_t previous, batch[240];    /* bounded, 16 kHz output */
    duck_tts_write16_fn write16;
    void *context;
} duck_tts_stream_t;

void duck_tts_stream_init(duck_tts_stream_t *, char *event, duck_tts_write16_fn, void *context);
esp_err_t duck_tts_stream_feed(duck_tts_stream_t *,const char *bytes,size_t n);
/* Feed one canonical padded base64 PCM16LE block into the shared resampler.
 * A framed voice block must be nonempty, even, and fit both caller's limits. */
esp_err_t duck_tts_pcm_feed64(duck_tts_stream_t *,const char *base64,size_t block_cap,size_t total_cap,bool whole_samples);
/* Canonical padded Base64 -> whole PCM16 samples, reusing the event storage. */
esp_err_t duck_tts_pcm_decode_in_place(char *value,size_t cap,size_t *bytes);
/* Feed raw PCM into the same resampler without a base64 round trip. */
esp_err_t duck_tts_pcm_feed_raw(duck_tts_stream_t *,const uint8_t *bytes,size_t n,size_t total_cap);
esp_err_t duck_tts_pcm_finish(duck_tts_stream_t *);
/* Only call at clean HTTP EOF. Accept a final unterminated terminal block,
 * never an incomplete PCM pair, missing terminator, or empty audio stream. */
esp_err_t duck_tts_stream_finish(duck_tts_stream_t *);
