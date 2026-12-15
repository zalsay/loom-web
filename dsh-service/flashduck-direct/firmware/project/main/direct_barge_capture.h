#pragma once
/* Single-owner, sample-counted capture policy for VAD on echo-cancelled audio.
 * The caller owns PSRAM buffers and audio/turn arbitration; no I/O here. */
#include <stdbool.h>
#include "direct_asr_wire.h"

#define DIRECT_BARGE_PREROLL_SAMPLES (DUCK_ASR_HZ * 320u / 1000u)
#define DIRECT_BARGE_TRIGGER_SAMPLES (DUCK_ASR_HZ * 96u / 1000u)
#define DIRECT_BARGE_QUIET_SAMPLES (DUCK_ASR_HZ * 640u / 1000u)
#define DIRECT_BARGE_MAX_FRAME_SAMPLES (DUCK_ASR_HZ * 64u / 1000u)

typedef struct {
    int16_t *history; /* DIRECT_BARGE_PREROLL_SAMPLES, owned by caller */
    uint8_t *wav;     /* DUCK_ASR_WAV_SIZE, owned by caller */
    size_t cursor, buffered, voiced, quiet, written;
    bool triggered, terminal;
} direct_barge_capture_t;

typedef enum {
    DIRECT_BARGE_KEEP,
    DIRECT_BARGE_READY,
    DIRECT_BARGE_DROP,
} direct_barge_action_t;

static inline void direct_barge_capture_init(direct_barge_capture_t *c, int16_t *history)
{
    *c = (direct_barge_capture_t){ .history = history };
}

static inline void direct_barge_clear_history(direct_barge_capture_t *c)
{
    if (c->buffered) {
        volatile int16_t *p = c->history;
        for (size_t i = 0; i < c->buffered; ++i) p[i] = 0;
    }
    c->buffered = c->cursor = 0;
}

/* Zero buffered pre-roll, then detach. Caller wipes/frees the WAV on abort. */
static inline void direct_barge_capture_clear(direct_barge_capture_t *c)
{
    direct_barge_clear_history(c);
    direct_barge_capture_init(c, c->history);
}

static inline bool direct_barge_valid_frame(const int16_t *pcm, size_t n)
{
    return pcm && n && n <= DIRECT_BARGE_MAX_FRAME_SAMPLES;
}

/* Only acknowledge one trigger per window. VAD must be positive continuously
 * for 96 ms; do not use raw microphone energy as the playback detector. */
static inline bool direct_barge_capture_observe(direct_barge_capture_t *c,
    const int16_t *pcm, size_t n, bool vad, bool audible)
{
    if (c->wav || c->terminal) return false;
    if (!audible || !c->history || !direct_barge_valid_frame(pcm, n)) {
        direct_barge_capture_clear(c);
        return false;
    }
    if (c->triggered) return false;
    const size_t until_wrap = DIRECT_BARGE_PREROLL_SAMPLES - c->cursor;
    const size_t first = n < until_wrap ? n : until_wrap;
    memcpy(c->history + c->cursor, pcm, first * sizeof(*pcm));
    if (n > first) memcpy(c->history, pcm + first, (n - first) * sizeof(*pcm));
    c->cursor = (c->cursor + n) % DIRECT_BARGE_PREROLL_SAMPLES;
    c->buffered += n;
    if (c->buffered > DIRECT_BARGE_PREROLL_SAMPLES) c->buffered = DIRECT_BARGE_PREROLL_SAMPLES;
    c->voiced = vad ? c->voiced + n : 0;
    if (c->voiced < DIRECT_BARGE_TRIGGER_SAMPLES) return false;
    c->triggered = true;
    return true;
}

/* Attach after observe fires. Include the trigger frame exactly once, in the
 * pre-roll. Keep the fixed 4 s WAV format with zero padding after the endpoint. */
static inline bool direct_barge_capture_begin(direct_barge_capture_t *c, uint8_t *wav)
{
    if (!wav || !c->triggered || !c->buffered || c->wav || c->terminal) return false;
    memset(wav, 0, DUCK_ASR_WAV_SIZE);
    duck_asr_wav_header(wav);
    size_t drain = 0;
    const size_t oldest = c->buffered == DIRECT_BARGE_PREROLL_SAMPLES ? c->cursor : 0;
    const size_t until_wrap = DIRECT_BARGE_PREROLL_SAMPLES - oldest;
    const size_t first = c->buffered < until_wrap ? c->buffered : until_wrap;
    duck_asr_append(wav, &c->written, &drain, c->history + oldest, first);
    if (c->buffered > first) {
        duck_asr_append(wav, &c->written, &drain, c->history, c->buffered - first);
    }
    direct_barge_clear_history(c);
    c->wav = wav;
    return true;
}

/* A trigger already confirmed voice, so a pause immediately after playback
 * stops can still finish the turn. At 4 s, keep the bounded full WAV. */
static inline direct_barge_action_t direct_barge_capture_feed(direct_barge_capture_t *c,
    const int16_t *pcm, size_t n, bool vad)
{
    if (!c->wav || c->terminal) return DIRECT_BARGE_DROP;
    if (!direct_barge_valid_frame(pcm, n)) {
        c->terminal = true;
        return DIRECT_BARGE_DROP;
    }
    size_t drain = 0;
    const size_t used = duck_asr_append(c->wav, &c->written, &drain, pcm, n);
    c->quiet = vad ? 0 : c->quiet + n;
    if (used == DUCK_ASR_SAMPLES || c->quiet >= DIRECT_BARGE_QUIET_SAMPLES) {
        c->terminal = true;
        return DIRECT_BARGE_READY;
    }
    return DIRECT_BARGE_KEEP;
}
