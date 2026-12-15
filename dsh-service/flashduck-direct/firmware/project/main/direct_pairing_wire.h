#pragma once

#include <stdbool.h>
#include <stddef.h>

#define DIRECT_PAIRING_CODE_LEN 4u
#define DIRECT_PAIRING_REPLY_LIMIT 256u
#define DIRECT_PAIRING_TTL_S 180

typedef enum { PAIR_WIRE_UNBOUND, PAIR_WIRE_BOUND, PAIR_WIRE_PENDING } direct_pairing_remote_t;
typedef struct {
    direct_pairing_remote_t state;
    char code[DIRECT_PAIRING_CODE_LEN + 1];
    int expires_in;
} direct_pairing_reply_t;

static inline bool direct_pairing_code_valid(const char *code)
{
    if (!code) return false;
    for (size_t i = 0; i < DIRECT_PAIRING_CODE_LEN; ++i) {
        const char c = code[i];
        if (c < '0' || c > '9') return false;
    }
    return code[DIRECT_PAIRING_CODE_LEN] == '\0';
}
/* Input need not be NUL-terminated. Does not modify out on malformed input. */
bool direct_pairing_parse(const char *json, size_t len, direct_pairing_reply_t *out);
#define DIRECT_PAIRING_REQUEST_LEN 81u
void direct_pairing_request_body(const unsigned char *key,
                                 char out[DIRECT_PAIRING_REQUEST_LEN + 1]);
