#pragma once

#include <stdbool.h>
#include "direct_pairing_wire.h"
#include "esp_err.h"
#include "duck_board_key.h"

typedef enum {
    DUCK_PAIR_HIDDEN, DUCK_PAIR_CHECKING, DUCK_PAIR_CODE, DUCK_PAIR_BOUND, DUCK_PAIR_RETRY, DUCK_PAIR_WIFI,
} direct_pairing_view_t;

/* Initialize the shared, immutable boot identity after Wi-Fi and time are ready.
 * Fail closed for this boot if NVS is unreadable; do not replace an existing key. */
bool direct_pairing_identity_init(void);
/* Safe snapshot; on failure the caller buffer is cleared. */
bool direct_pairing_copy_key(unsigned char key[DUCK_BOARD_KEY_BYTES]);

/* AI mode only. The network worker never touches LCD, audio, USB or motion. */
esp_err_t direct_pairing_start(void);
void direct_pairing_online(bool online);
void direct_pairing_request(void);
/* Copy the current screen state atomically. Remaining seconds are 0 in non-code views. */
direct_pairing_view_t direct_pairing_view(char code[DIRECT_PAIRING_CODE_LEN + 1], unsigned *seconds);
