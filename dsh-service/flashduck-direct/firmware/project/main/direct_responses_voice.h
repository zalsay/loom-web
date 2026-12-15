#pragma once
#include "duck_voice.h"

/* Safe to poll from the LCD task: request sent and transport still active. Speaking takes priority. */
bool direct_voice_waiting_for_reply(void);

int direct_voice_exchange(const char *board_key_hex, const char *base_json, const char *continuation,
                          uint8_t **wav, bool (*active)(int64_t), int64_t deadline, duck_voice_step_t *step,
                          duck_voice_metadata_t check, void *context);
