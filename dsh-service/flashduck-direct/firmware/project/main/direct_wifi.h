#pragma once

#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#define DIRECT_AGENT_PARTITION "duck_agent"
#define DIRECT_AGENT_NAMESPACE "agent_cfg"
/* Short flat JSON: leaves room even if each credential byte is escaped. */
#define DIRECT_WIFI_JSON_MAX 640
#define DIRECT_WIFI_PROFILE_MAX 8
#define DIRECT_WIFI_NO_PROFILE 255

typedef struct {
    char ssid[33];
    char password[64];
} direct_wifi_config_t;

typedef struct {
    uint8_t id;
    char ssid[33];
} direct_wifi_profile_t;

/* An invalid v2 record returns ESP_ERR_INVALID_STATE; other storage errors
 * pass through. Callers must serialize mutations. Output pointers are required. */
/* Load the selected profile. ESP_ERR_NOT_FOUND means there is none. */
esp_err_t direct_wifi_load(direct_wifi_config_t *out);
/* List in ID order, with no passwords. An empty list is ESP_OK. */
esp_err_t direct_wifi_list(direct_wifi_profile_t out[DIRECT_WIFI_PROFILE_MAX], size_t *count, uint8_t *selected);
/* Update by exact SSID or add without evicting. A full store returns ESP_ERR_NO_MEM. */
esp_err_t direct_wifi_save(const direct_wifi_config_t *config, uint8_t *id);
/* ESP_ERR_INVALID_ARG for an out-of-range ID; ESP_ERR_NOT_FOUND for a free slot. */
esp_err_t direct_wifi_select(uint8_t id);
/* Caller must NUL-terminate the HTTP body at body[size]. */
esp_err_t direct_wifi_parse(const char *body, size_t size, direct_wifi_config_t *out);
void direct_wifi_clear(void *buffer, size_t size);
