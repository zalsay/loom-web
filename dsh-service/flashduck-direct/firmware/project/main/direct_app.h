#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

/* Wire directions are stable across the web and BLE transports. */
bool direct_app_move(uint8_t direction);
esp_err_t direct_app_begin_pairing(uint32_t *passkey);
esp_err_t direct_app_pair_complete(const uint8_t peer_id[7]);
bool direct_app_peer_allowed(const uint8_t peer_id[7]);
