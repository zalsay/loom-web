#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>

/* ESP-SR 2.6.2's packed model reader assumes trusted offsets/counts. An
 * optional peripheral (voice) must fail closed, not crash the AP on a missing,
 * stale or partial model flash. Allow only WakeNet9, MN6-CN and its FST assets.
 * CRC32 is a read/corruption check, not a signature. Hashes cover original
 * registry asset BYTES rather than the packer's filesystem-dependent order. */
#define DIRECT_WAKE_MODEL_NAME "wn9_xiaoyaxiaoya_tts2"
#define DIRECT_VOICE_PACK_GROUPS 3u

typedef uint32_t (*direct_voice_crc32_t)(uint32_t, const uint8_t *, uint32_t);
static inline uint32_t direct_voice_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline bool direct_voice_pack_valid(const uint8_t *pack, size_t size, direct_voice_crc32_t crc32)
{
    static const struct { const char *group, *name; uint32_t size, crc; } files[] = {
        {"mn6_cn", "_MODEL_INFO_", 158, 0x39c55b7a}, {"mn6_cn", "mn6_index", 4008, 0xa7881bb6},
        {"mn6_cn", "mn6_data", 3682928, 0x82692bbe}, {"mn6_cn", "vocab", 6601, 0xbfc59b42},
        {"fst", "commands_cn.txt", 7298, 0xb2ca54f7}, {"fst", "commands_en.txt", 2350, 0x82002ec1},
        {DIRECT_WAKE_MODEL_NAME, "_MODEL_INFO_", 44, 0xa36dbc8e},
        {DIRECT_WAKE_MODEL_NAME, "wn9_data", 289638, 0x04dce6c8},
        {DIRECT_WAKE_MODEL_NAME, "wn9_index", 1200, 0xf183d6a6},
    };
    const size_t nfiles = sizeof(files)/sizeof(files[0]);
    const size_t header_size = 4 + DIRECT_VOICE_PACK_GROUPS * 36 + nfiles * 40;
    if (!pack || !crc32 || size < header_size || direct_voice_u32(pack) != DIRECT_VOICE_PACK_GROUPS) return false;
    size_t pos = 4, payload = header_size;
    unsigned seen = 0;
    for (unsigned g = 0; g < DIRECT_VOICE_PACK_GROUPS; ++g) {
        if (pos + 36 > header_size) return false;
        const char *group = (const char *)pack + pos;
        const uint32_t count = direct_voice_u32(pack + pos + 32);
        if (!(strncmp(group, "mn6_cn", 32) == 0 && count == 4) &&
            !(strncmp(group, "fst", 32) == 0 && count == 2) &&
            !(strncmp(group, DIRECT_WAKE_MODEL_NAME, 32) == 0 && count == 3)) return false;
        pos += 36;
        for (uint32_t j = 0; j < count; ++j) {
            if (pos + 40 > header_size) return false;
            const char *name = (const char *)pack + pos;
            const uint32_t offset = direct_voice_u32(pack + pos + 32), len = direct_voice_u32(pack + pos + 36);
            if (offset != payload || offset > size || len > size-offset) return false;
            size_t i = 0;
            while (i < nfiles && (strncmp(group, files[i].group, 32) || strncmp(name, files[i].name, 32))) ++i;
            if (i == nfiles || (seen & (1u << i)) || files[i].size != len ||
                files[i].crc != crc32(0, pack+offset, len)) return false;
            seen |= 1u << i;
            payload += len;
            pos += 40;
        }
    }
    return pos == header_size && seen == (1u << nfiles)-1;
}
