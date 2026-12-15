#pragma once
/* Opus uplink for the DR01 voice transport.

   Matches the Pad profile exactly: 16 kHz mono, 60 ms frames, VOIP mode,
   complexity 0, CBR 12 kbps, DTX off. The wire payload is the DR01 framing:
   repeated [big-endian uint16 packet length][Opus packet]. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DUCK_OPUS_RATE 16000u
#define DUCK_OPUS_FRAME_MS 60u
#define DUCK_OPUS_FRAME_SAMPLES (DUCK_OPUS_RATE * DUCK_OPUS_FRAME_MS / 1000u)
#define DUCK_OPUS_BITRATE 12000
#define DUCK_OPUS_PACKET_MAX 127u
#define DUCK_OPUS_FRAMED_MAX (2u + DUCK_OPUS_PACKET_MAX)
#define DUCK_OPUS_MAX_SAMPLES (4u * DUCK_OPUS_RATE)
#define DUCK_OPUS_MAX_FRAMES \
    ((DUCK_OPUS_MAX_SAMPLES + DUCK_OPUS_FRAME_SAMPLES - 1u) / DUCK_OPUS_FRAME_SAMPLES)
#define DUCK_OPUS_MAX_BYTES (DUCK_OPUS_MAX_FRAMES * DUCK_OPUS_FRAMED_MAX)

typedef struct {
    void *encoder;
} duck_opus_t;

/* Create one single-turn encoder. Returns false when Opus is unavailable. */
bool duck_opus_open(duck_opus_t *opus);
void duck_opus_close(duck_opus_t *opus);

/* Encode `samples` of 16 kHz mono S16LE into the framed payload. The tail is
   zero-padded to a whole 60 ms frame. Returns bytes written, or 0 on failure
   (including output overflow). */
size_t duck_opus_encode(duck_opus_t *opus, const int16_t *pcm, size_t samples,
                        uint8_t *out, size_t cap);

/* Encode a complete turn on a separate PSRAM stack. Blocks until the encoder
   is stopped and joined so the caller retains exclusive buffer ownership. */
size_t duck_opus_encode_turn(const int16_t *pcm, size_t samples, uint8_t *out, size_t cap);
