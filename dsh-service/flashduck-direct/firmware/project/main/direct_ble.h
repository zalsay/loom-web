#ifndef FLASHDUCK_DIRECT_BLE_H
#define FLASHDUCK_DIRECT_BLE_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#define DIRECT_BLE_NAME "FlashDuck"
#define DIRECT_BLE_SERVICE_UUID "5b5d1c00-2e0b-4ca5-9d15-4204b791da8e"
#define DIRECT_BLE_PAIR_UUID    "5b5d1c01-2e0b-4ca5-9d15-4204b791da8e"
#define DIRECT_BLE_MOVE_UUID    "5b5d1c02-2e0b-4ca5-9d15-4204b791da8e"
#define DIRECT_BLE_VOICE_UUID   "5b5d1c03-2e0b-4ca5-9d15-4204b791da8e"
#define DIRECT_BLE_ACTION_UUID  "5b5d1c04-2e0b-4ca5-9d15-4204b791da8e"
#define DIRECT_BLE_PAIR_WINDOW_S 300u
#define DIRECT_BLE_CHROMECAST_SCAN_S 15u

typedef enum {
    DIRECT_BLE_SEARCH_IDLE = 0,
    DIRECT_BLE_SEARCHING,
    DIRECT_BLE_SEARCH_CONNECTING,
    DIRECT_BLE_SEARCH_PAIRING,
    DIRECT_BLE_SEARCH_NOT_FOUND,
    DIRECT_BLE_SEARCH_ERROR,
    DIRECT_BLE_SEARCH_CONNECT_ERROR,
    DIRECT_BLE_SEARCH_PAIR_ERROR,
    DIRECT_BLE_SEARCH_BUSY,
} direct_ble_search_state_t;

typedef enum {
    DIRECT_BLE_REMOTE_OFFLINE = 0,
    DIRECT_BLE_REMOTE_CONNECTING,
    DIRECT_BLE_REMOTE_CONNECTED,
} direct_ble_remote_link_t;

/* AI mode only. A local BOOT hold permits first-time SC enrollment; the
 * resulting peer is independent of legacy and cloud pairing. Move writes are
 * one byte: historical neck 0=center, 1=left, 2=right; gait extension
 * 3=forward, 4=backward, 5=turn left, 6=turn right (one walk/turn cycle).
 * Voice writes are exactly one byte 1 and actions are bounded JSON. Writes
 * synchronously reserve the existing neck-motion, gait or voice slot;
 * callbacks never perform PWM, recording, ASR, model, or TTS work. */
esp_err_t direct_ble_start(void);
/* The first AI boot has no authorized peer. A 2–5 s BOOT press opens one
 * five minutes of local SC enrollment; the LCD reads this view without exposing
 * the passkey to logs. */
bool direct_ble_open_pairing(void);
bool direct_ble_pairing_view(char code[7], unsigned *seconds);

/* Local AI command: bounded discovery and encrypted HID remote setup.
 * The outbound link is not a FlashDuck control peer. */
esp_err_t direct_ble_connect_chromecast(void);
/* Atomically snapshots the manual setup page and, if requested, the current
 * encrypted HID link state. Connected does not imply input reports are ready. */
direct_ble_search_state_t direct_ble_chromecast_search_view(direct_ble_remote_link_t *link);
#endif
