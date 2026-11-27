#ifndef FLASHDUCK_DIRECT_BLE_H
#define FLASHDUCK_DIRECT_BLE_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#define DIRECT_BLE_NAME "FlashDuck"
#define DIRECT_BLE_SERVICE_UUID "5b5d1c00-2e0b-4ca5-9d15-4204b791da8e"
#define DIRECT_BLE_PAIR_UUID    "5b5d1c01-2e0b-4ca5-9d15-4204b791da8e"
#define DIRECT_BLE_MOVE_UUID    "5b5d1c02-2e0b-4ca5-9d15-4204b791da8e"

/* Call once per boot, after NVS initialization: pairing=true only after the AP
 * page explicitly arms pairing, or pairing=false only in saved BLE mode.
 * Pairing passkey is 0..999999 (show all six digits, including leading zeroes);
 * it is ignored in control mode. ESP_OK means the startup task was queued,
 * not that the controller is advertising yet. The app owns expiry and restart.
 * The pairing characteristic is an authenticated read; control takes exactly
 * one byte (0=center, 1=left, 2=right) in a write with response. */
esp_err_t direct_ble_start(bool pairing, uint32_t passkey);

#endif
