#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* FlashDuck CAM board only (240x240 ST7789, SPI3). Call from a task. Full
 * synchronous redraw; never unlocks motion or opens a network connection.
 * AP accepts the local SSID + PIN. Unsupported text/width is rejected rather
 * than truncated. A concurrent caller receives ESP_ERR_INVALID_STATE. */
esp_err_t direct_display_ap(const char *ssid, const char *password);
esp_err_t direct_display_ble(void);

#ifdef __cplusplus
}
#endif
