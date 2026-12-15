#pragma once

#include <stddef.h>
#include <stdint.h>

#define DIRECT_REMOTE_ACTION_MAX 128
#define DIRECT_REMOTE_STEPS_MAX 10

typedef enum {
    DIRECT_REMOTE_ACTION_OK = 0,
    DIRECT_REMOTE_ACTION_INVALID,
    DIRECT_REMOTE_ACTION_UNSUPPORTED,
} direct_remote_action_result_t;

#define DIRECT_REMOTE_PLAN_MAX (2 + 2 * DIRECT_REMOTE_STEPS_MAX)
typedef struct {
    uint8_t count;
    uint8_t plan[DIRECT_REMOTE_PLAN_MAX];
} direct_remote_motion_t;

/* Parses the authenticated BLE action payload without performing I/O. The
 * direct image owns only GPIO7 (neck), so body/leg/mouth upstream actions are
 * reported as unsupported rather than mapped to unrelated pins. */
direct_remote_action_result_t direct_remote_parse_action(const char *payload,
                                                          size_t length,
                                                          direct_remote_motion_t *out);
