#pragma once

#include <stdbool.h>
#include <stddef.h>

#define DUCK_BOARD_KEY_BYTES 32u
#define DUCK_BOARD_KEY_HEX_LEN (2u * DUCK_BOARD_KEY_BYTES)
#define DUCK_BOARD_AUTH_SCHEME "FlashDuck "
#define DUCK_BOARD_AUTH_SIZE (sizeof(DUCK_BOARD_AUTH_SCHEME) + DUCK_BOARD_KEY_HEX_LEN)

static inline void duck_board_key_encode(const unsigned char key[DUCK_BOARD_KEY_BYTES],
                                         char out[DUCK_BOARD_KEY_HEX_LEN + 1])
{
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < DUCK_BOARD_KEY_BYTES; ++i) {
        out[2 * i] = hex[key[i] >> 4];
        out[2 * i + 1] = hex[key[i] & 15u];
    }
    out[DUCK_BOARD_KEY_HEX_LEN] = '\0';
}

static inline bool duck_board_key_valid(const char *key_hex)
{
    if (!key_hex) return false;
    for (size_t i = 0; i < DUCK_BOARD_KEY_HEX_LEN; ++i) {
        const char c = key_hex[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return key_hex[DUCK_BOARD_KEY_HEX_LEN] == '\0';
}
