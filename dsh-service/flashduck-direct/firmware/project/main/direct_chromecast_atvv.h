#pragma once
/* Pure ATVV v1 wire/capture helpers. No I/O, allocation, or session policy. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DIRECT_CHROMECAST_ATVV_VERSION_1_0 0x0100u
#define DIRECT_CHROMECAST_ATVV_CODEC_IMA_16K 0x02u
#define DIRECT_CHROMECAST_ATVV_TRIGGER_HOST 0x00u
#define DIRECT_CHROMECAST_ATVV_TRIGGER_PHYSICAL 0x03u
#define DIRECT_CHROMECAST_ATVV_MAX_FRAME_BYTES 512u
#define DIRECT_CHROMECAST_ATVV_GET_CAPS_SIZE 6u

extern const uint8_t direct_chromecast_atvv_get_caps[DIRECT_CHROMECAST_ATVV_GET_CAPS_SIZE];

typedef enum {
    DIRECT_CHROMECAST_ATVV_UNKNOWN,
    DIRECT_CHROMECAST_ATVV_MALFORMED,
    DIRECT_CHROMECAST_ATVV_CAPS,
    DIRECT_CHROMECAST_ATVV_START,
    DIRECT_CHROMECAST_ATVV_STOP,
    DIRECT_CHROMECAST_ATVV_SEARCH,
    DIRECT_CHROMECAST_ATVV_SYNC,
    DIRECT_CHROMECAST_ATVV_REFUSED,
} direct_chromecast_atvv_kind_t;

typedef struct {
    direct_chromecast_atvv_kind_t kind;
    uint8_t opcode;
    /* CAPS: peer values; the caller still validates version/codec/frame bounds. */
    uint16_t version, frame_bytes;
    uint8_t codecs, interaction;
    /* START: hold-to-talk and host-open have different trigger values. */
    uint8_t trigger, codec, sid;
    /* STOP: the optional second byte is a reason, not the START session ID. */
    bool has_stop_reason;
    uint8_t stop_reason;
    /* SYNC: signed big-endian predictor on wire; raw step index (decoder clamps). */
    int16_t predictor;
    uint8_t index;
} direct_chromecast_atvv_event_t;

/* Minimum lengths (including opcode): CAPS/SYNC 7, START 4, STOP/SEARCH/REFUSED 1. */
direct_chromecast_atvv_event_t direct_chromecast_atvv_parse(const uint8_t *data, size_t len);

/* Zero-initialize before first use; fields are private to the helper. The caller
 * serializes access and keeps the destination exclusively owned until finish or
 * abandonment. To abandon, clear the state and discard the WAV without finish. */
typedef struct {
    uint8_t *wav;
    size_t frame_bytes, pending_bytes, samples;
    uint8_t pending[DIRECT_CHROMECAST_ATVV_MAX_FRAME_BYTES];
    int32_t predictor;
    int16_t sync_predictor;
    uint8_t index, sync_index;
    bool sync_pending, finish_frame_before_sync;
} direct_chromecast_atvv_audio_t;

/* Start a new decode into a caller-owned buffer of at least DUCK_ASR_WAV_SIZE.
 * Writes the fixed 16 kHz mono PCM16 WAV header; invalid arguments change nothing. */
bool direct_chromecast_atvv_begin(direct_chromecast_atvv_audio_t *audio,
                                  uint8_t *wav, size_t wav_size, size_t frame_bytes);
/* Apply predictor/index at the next boundary; any already-started frame is old. */
void direct_chromecast_atvv_sync(direct_chromecast_atvv_audio_t *audio,
                                 int16_t predictor, uint8_t index);
/* Audio notification boundaries need not align with negotiated ADPCM frames.
 * Returns decoded samples only, capped at DUCK_ASR_SAMPLES. Input must not alias
 * decoder state or the WAV buffer. Trailing fragments count only after finish. */
size_t direct_chromecast_atvv_feed(direct_chromecast_atvv_audio_t *audio,
                                  const uint8_t *data, size_t len);
size_t direct_chromecast_atvv_samples(const direct_chromecast_atvv_audio_t *audio);
/* Decode the final fragment, zero-pad unused PCM, and detach the destination.
 * Returns actual (not padded) samples for the caller's minimum-clip policy. */
size_t direct_chromecast_atvv_finish(direct_chromecast_atvv_audio_t *audio);
