#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "duck_board_key.h"

#define DUCK_USB_TEXT_MAX 512
#define DUCK_REPLY_MAX 2048
#define DUCK_TOKEN_MAX 3072

typedef struct {
    char ssid[33], psk[64], board_key_hex[DUCK_BOARD_KEY_HEX_LEN + 1];
} duck_ai_config_t;

/* Config storage remains owned by the caller for the life of this boot. */
esp_err_t duck_port_start(const duck_ai_config_t *config);
esp_err_t duck_port_submit(const char *text);
char *duck_port_take_reply(void); /* caller frees */
bool duck_port_text_valid(const char *text, size_t limit, bool multiline);
void duck_port_core_online(bool ok);
void duck_port_llm_configure(const duck_ai_config_t *config);
int duck_port_last_status(void);
