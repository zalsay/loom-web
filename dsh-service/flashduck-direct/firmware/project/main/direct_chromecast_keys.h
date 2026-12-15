#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* HID-over-GATT Report Reference (2A4D characteristic, 2908 descriptor).
 * The value notification does not include its Report ID. */
static inline bool direct_cc_keys_report_ref(const uint8_t *value, size_t size)
{
    return size == 2 && value && value[0] == 2 && value[1] == 1;
}

typedef enum {
    DIRECT_CC_KEY_NONE,
    DIRECT_CC_KEY_UP,
    DIRECT_CC_KEY_DOWN,
    DIRECT_CC_KEY_LEFT,
    DIRECT_CC_KEY_RIGHT,
    DIRECT_CC_KEY_BACK,
    DIRECT_CC_KEY_OTHER,
} direct_cc_key_t;

typedef struct {
    bool held;
} direct_cc_keys_t;

/* Decode an already validated two-byte report, including held snapshots. */
static inline direct_cc_key_t direct_cc_key_usage(const uint8_t value[2])
{
    switch ((unsigned)value[0] | ((unsigned)value[1] << 8)) {
    case 0: return DIRECT_CC_KEY_NONE;
    case 0x42: return DIRECT_CC_KEY_UP;
    case 0x43: return DIRECT_CC_KEY_DOWN;
    case 0x44: return DIRECT_CC_KEY_LEFT;
    case 0x45: return DIRECT_CC_KEY_RIGHT;
    case 0x0224: return DIRECT_CC_KEY_BACK; /* HID Consumer AC Back */
    default: return DIRECT_CC_KEY_OTHER;
    }
}

/* 0x011B sends the 16-bit Consumer usage, despite declaring a 3-byte
 * input report. Do not pad/truncate/guess a wider layout here. Non-arrow
 * presses also consume the edge (until an actual all-zero release). */
static inline direct_cc_key_t direct_cc_keys_input(direct_cc_keys_t *keys,
                                                  const uint8_t *value, size_t size)
{
    if (size != 2 || !value) return DIRECT_CC_KEY_NONE;
    const direct_cc_key_t key = direct_cc_key_usage(value);
    const bool held = keys->held;
    keys->held = key != DIRECT_CC_KEY_NONE;
    return held ? DIRECT_CC_KEY_NONE : key;
}
