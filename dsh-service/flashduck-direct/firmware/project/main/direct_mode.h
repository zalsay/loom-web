#pragma once
#include <stdbool.h>
#include <stdint.h>

/* Fixed values for the remembered NVS mode. PAD is intentionally invalid. */
typedef enum { DIRECT_AP = 0, DIRECT_AI = 1, DIRECT_PAD_RESERVED = 2, DIRECT_RESTARTING = 3 } direct_mode_t;
/* A boot request for ordinary AI mode plus local LCD-only test hints. Not a runtime mode. */
#define DIRECT_BOOT_AI_VOICE_TEST 4u
typedef enum { DIRECT_MODE_DENY, DIRECT_MODE_STAY, DIRECT_MODE_SWITCH } direct_mode_action_t;
direct_mode_t direct_mode_boot(uint8_t saved);
direct_mode_action_t direct_mode_decide(direct_mode_t current, direct_mode_t requested);
bool direct_mode_can_move(direct_mode_t mode);
