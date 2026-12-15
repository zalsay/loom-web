#pragma once

#include "direct_ble.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* FlashDuck CAM board only (240x240 ST7789, SPI3). Call from a task. Full
 * synchronous redraw; never unlocks motion or opens a network connection.
 * AP accepts the local SSID + PIN. Unsupported text/width is rejected rather
 * than truncated. A concurrent caller receives ESP_ERR_INVALID_STATE. */
esp_err_t direct_display_ap(const char *ssid, const char *password);
esp_err_t direct_display_ap_voice(const char *ssid, const char *password);
esp_err_t direct_display_ai(const char *status);
/* NULL omits the temporary feedback row, not the remote status. */
esp_err_t direct_display_ai_feedback(const char *status, const char *feedback, direct_ble_remote_link_t remote);
esp_err_t direct_display_pairing(const char *code, unsigned seconds);
esp_err_t direct_display_ble_pairing(const char *code, unsigned seconds);
esp_err_t direct_display_chromecast(direct_ble_search_state_t state);

#ifdef __cplusplus
}
#endif
