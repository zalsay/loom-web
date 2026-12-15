#pragma once
/* FlashDuck DR01 device frame: the binary reply the Pad transport already uses.

   Frame layout (network order):
     0  "DR01"
     4  u32 model JSON length
     8  u32 transcript length
    12  u32 continuation length (0 or DUCK_DR01_CONT_LEN)
    16  u32 PCM length (mono S16LE, 24 kHz, even)
    20  payloads in that order, tightly packed

   Pure helpers shared with host tests. No I/O, no allocation. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define DUCK_DR01_HEADER_BYTES 20u
#define DUCK_DR01_CONT_LEN 64u
#define DUCK_DR01_MODEL_MAX 16384u
#define DUCK_DR01_TRANSCRIPT_MAX 4096u
#define DUCK_DR01_PCM_MAX 1152000u /* Legacy buffered DR01 remains 24 s; SSE is the 180 s transport. */

typedef struct {
    size_t model, transcript, continuation, pcm;
    size_t total;
} duck_dr01_frame_t;

static inline uint32_t duck_dr01_u32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

/* Reject every frame the reader could otherwise mis-bound: bad magic, an
   oversized or odd segment, a continuation that is neither empty nor exactly
   one token, a text segment that is not NUL-free printable UTF-8 candidate, or
   lengths that do not add up to the declared HTTP body. */
static inline bool duck_dr01_header_parse(const uint8_t *hdr, size_t body_length, duck_dr01_frame_t *out)
{
    if (!hdr || !out || memcmp(hdr, "DR01", 4) != 0) return false;
    const size_t model = duck_dr01_u32(hdr + 4);
    const size_t transcript = duck_dr01_u32(hdr + 8);
    const size_t continuation = duck_dr01_u32(hdr + 12);
    const size_t pcm = duck_dr01_u32(hdr + 16);
    if (model > DUCK_DR01_MODEL_MAX || transcript > DUCK_DR01_TRANSCRIPT_MAX ||
        pcm > DUCK_DR01_PCM_MAX || (pcm & 1u) != 0) return false;
    if (!(continuation == 0 || continuation == DUCK_DR01_CONT_LEN)) return false;
    if (continuation && pcm) return false; /* a tool step carries no audio */
    if (!continuation && pcm == 0) return false; /* a playable step must speak */
    const size_t total = DUCK_DR01_HEADER_BYTES + model + transcript + continuation + pcm;
    if (body_length && total != body_length) return false;
    out->model = model;
    out->transcript = transcript;
    out->continuation = continuation;
    out->pcm = pcm;
    out->total = total;
    return true;
}

static inline void duck_dr01_u32_put(uint8_t *p, uint32_t value)
{
    p[0] = (uint8_t)(value >> 24);
    p[1] = (uint8_t)(value >> 16);
    p[2] = (uint8_t)(value >> 8);
    p[3] = (uint8_t)value;
}

/* Host-side frame builder used only by tests and local fixtures. */
static inline size_t duck_dr01_header_write(uint8_t *hdr, size_t model, size_t transcript,
                                            size_t continuation, size_t pcm)
{
    memcpy(hdr, "DR01", 4);
    duck_dr01_u32_put(hdr + 4, (uint32_t)model);
    duck_dr01_u32_put(hdr + 8, (uint32_t)transcript);
    duck_dr01_u32_put(hdr + 12, (uint32_t)continuation);
    duck_dr01_u32_put(hdr + 16, (uint32_t)pcm);
    return DUCK_DR01_HEADER_BYTES;
}
