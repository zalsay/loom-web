#pragma once

#include <stdbool.h>
#include <stdint.h>


/* MN6 2.6.2 thresholds are exp(normalized log-path score), not calibrated
 * confidence percentages. The CTC branch truncates the log cutoff to an int;
 * 0.94 and 0.50 both become 0, while 0.10 keeps its native -2 cutoff. Keep the
 * dispatch floor separate and require recent acoustic activity as well. */
#define DIRECT_VOICE_DECODER_THRESHOLD 0.10f
#define DIRECT_VOICE_MIN_SCORE 0.115f
#define DIRECT_VOICE_FOLLOWUP_US INT64_C(8000000)
#define DIRECT_VOICE_WAKE_ID 318
#define DIRECT_VOICE_CONFIG_ID 317
#define DIRECT_VOICE_VOLUME_UP_ID 319
#define DIRECT_VOICE_VOLUME_DOWN_ID 320
#define DIRECT_VOICE_PAIR_ID 321
#define DIRECT_VOICE_CHROMECAST_ID 322
#define DIRECT_VOICE_NO_MATCH 0
#define DIRECT_VOICE_UNCERTAIN -1
#define DIRECT_VOICE_MAX_RESULTS 5u /* esp_mn_results_t in ESP-SR 2.6.2. */
#define DIRECT_VOICE_GREETING_DRAIN_FRAMES 5u /* 160 ms of RX after speaker release. */
#define DIRECT_VOICE_END_QUIET_FRAMES 20u   /* 640 ms; longer than the decoder's activity tail. */
#define DIRECT_VOICE_MAX_CAPTURE_FRAMES 125u /* 4 s at 16 kHz, including endpoint silence. */

/* For the pinned model's 32 ms frames: filter mains/slow offset before scoring
 * activity. Require 128 ms of energetic frames in the utterance and allow a
 * 480 ms tail for the decoder to finish on a pause. Idle hits never dispatch. */
#define DIRECT_VOICE_FRAME_SAMPLES 512u
enum { DIRECT_VOICE_ACTIVE_RMS = 800, DIRECT_VOICE_ACTIVE_FRAMES = 4, DIRECT_VOICE_TAIL_FRAMES = 15 };
typedef struct {
    int32_t dc_q8;
    unsigned energetic_frames;
    unsigned tail_frames;
    bool initialized;
    bool energetic;
} direct_voice_activity_t;

static inline bool direct_voice_frontend(direct_voice_activity_t *state, const int16_t *raw, int16_t *filtered)
{
    if (!state->initialized) {
        state->dc_q8 = raw[0] * 256;
        state->initialized = true;
    }
    uint64_t energy = 0;
    for (unsigned i = 0; i < DIRECT_VOICE_FRAME_SAMPLES; ++i) {
        state->dc_q8 += (raw[i] * 256 - state->dc_q8) * 39 / 1000;
        const int32_t sample = raw[i] - state->dc_q8 / 256;
        const int32_t clamped = sample > INT16_MAX ? INT16_MAX : sample < INT16_MIN ? INT16_MIN : sample;
        filtered[i] = (int16_t)clamped;
        energy += (uint32_t)(clamped * clamped);
    }
    state->energetic = energy >= DIRECT_VOICE_FRAME_SAMPLES * DIRECT_VOICE_ACTIVE_RMS * DIRECT_VOICE_ACTIVE_RMS;
    if (state->energetic) {
        if (state->energetic_frames < DIRECT_VOICE_ACTIVE_FRAMES) ++state->energetic_frames;
        state->tail_frames = DIRECT_VOICE_TAIL_FRAMES;
    } else if (state->tail_frames && --state->tail_frames == 0) {
        state->energetic_frames = 0;
    }
    return state->energetic_frames >= DIRECT_VOICE_ACTIVE_FRAMES;
}

typedef struct {
    int id;
    const char *pinyin;
    const char *label;
} direct_voice_command_t;

/* Mandarin mn6_cn uses space-separated toneless pinyin. Leave retired IDs
 * 314–316 unassigned; the FST returns command IDs in both result fields. */
static const direct_voice_command_t direct_voice_commands[] = {
    {DIRECT_VOICE_WAKE_ID, "xiao ya xiao ya", "小鸭小鸭"},
    {DIRECT_VOICE_CONFIG_ID, "kai qi pei zhi mo shi", "开启配置模式"},
    {DIRECT_VOICE_VOLUME_UP_ID, "zeng da yin liang", "增大音量"},
    {DIRECT_VOICE_VOLUME_DOWN_ID, "jian xiao yin liang", "减小音量"},
    {DIRECT_VOICE_PAIR_ID, "bang ding she bei", "绑定设备"},
    {DIRECT_VOICE_CHROMECAST_ID, "lian jie yao kong qi", "连接遥控器"},
};

static inline bool direct_voice_is_command(int id)
{
    for (unsigned i = 0; i < sizeof(direct_voice_commands) / sizeof(direct_voice_commands[0]); ++i) {
        if (direct_voice_commands[i].id == id) return true;
    }
    return false;
}

static inline int direct_voice_match(bool active, int count, const int *id, const int *phrase_id, const float *score)
{
    if (!active || count <= 0 || (unsigned)count > DIRECT_VOICE_MAX_RESULTS) return DIRECT_VOICE_NO_MATCH;
    int accepted = DIRECT_VOICE_NO_MATCH;
    bool possible_control = false;
    for (int i = 0; i < count; ++i) {
        if (id[i] != phrase_id[i] || !direct_voice_is_command(id[i]) ||
            !(score[i] >= DIRECT_VOICE_DECODER_THRESHOLD && score[i] <= 1.0f)) continue;
        possible_control = true;
        if (score[i] < DIRECT_VOICE_MIN_SCORE) continue;
        if (accepted && accepted != id[i]) return DIRECT_VOICE_UNCERTAIN;
        accepted = id[i];
    }
    /* Weak or conflicting local hits must not fall through to cloud audio. */
    return !accepted && possible_control ? DIRECT_VOICE_UNCERTAIN : accepted;
}

static inline bool direct_voice_should_wake(int match, bool busy)
{
    return !busy && match == DIRECT_VOICE_WAKE_ID;
}

typedef struct {
    int64_t start_by_us;
    unsigned frames;
    unsigned quiet;
    bool speech;
} direct_voice_followup_t;

typedef enum {
    DIRECT_VOICE_KEEP, DIRECT_VOICE_DROP, DIRECT_VOICE_TO_CONFIG, DIRECT_VOICE_TO_AI,
    DIRECT_VOICE_VOLUME_UP, DIRECT_VOICE_VOLUME_DOWN, DIRECT_VOICE_PAIR, DIRECT_VOICE_CHROMECAST,
} direct_voice_route_t;

/* Only entered AFTER local acknowledgement and RX settling. Wait for one
 * utterance, then classify locally before allowing any buffered audio out.
 * Drop partial/overlong input instead of sending an unclassified prefix. */
static inline direct_voice_route_t direct_voice_followup(direct_voice_followup_t *f,
    int64_t now_us, bool energetic, bool active, int match)
{
    if (!f->frames && (now_us >= f->start_by_us || !energetic)) {
        return now_us >= f->start_by_us ? DIRECT_VOICE_DROP : DIRECT_VOICE_KEEP;
    }
    ++f->frames;
    if (match == DIRECT_VOICE_CONFIG_ID) return DIRECT_VOICE_TO_CONFIG;
    if (match == DIRECT_VOICE_VOLUME_UP_ID) return DIRECT_VOICE_VOLUME_UP;
    if (match == DIRECT_VOICE_VOLUME_DOWN_ID) return DIRECT_VOICE_VOLUME_DOWN;
    if (match == DIRECT_VOICE_PAIR_ID) return DIRECT_VOICE_PAIR;
    if (match == DIRECT_VOICE_CHROMECAST_ID) return DIRECT_VOICE_CHROMECAST;
    if (match == DIRECT_VOICE_WAKE_ID || match == DIRECT_VOICE_UNCERTAIN) return DIRECT_VOICE_DROP;
    f->speech |= active;
    f->quiet = energetic ? 0u : f->quiet + 1u;
    if (f->quiet >= DIRECT_VOICE_END_QUIET_FRAMES) {
        return f->speech ? DIRECT_VOICE_TO_AI : DIRECT_VOICE_DROP;
    }
    return f->frames >= DIRECT_VOICE_MAX_CAPTURE_FRAMES ? DIRECT_VOICE_DROP : DIRECT_VOICE_KEEP;
}
