#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "direct_gait.h"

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

typedef enum {
    DIRECT_REMOTE_CONTROL_NECK = 0,
    DIRECT_REMOTE_CONTROL_GAIT,
    DIRECT_REMOTE_CONTROL_STOP,
} direct_remote_control_kind_t;

typedef struct {
    direct_gait_kind_t kind;
    int8_t direction; /* +1 forward/left, -1 backward/right */
    uint8_t steps;
} direct_remote_gait_t;

typedef struct {
    direct_remote_control_kind_t kind;
    direct_remote_gait_t gait;
    uint8_t count;
    uint8_t plan[DIRECT_REMOTE_PLAN_MAX];
} direct_remote_control_t;

/* Parses the authenticated BLE action payload without performing I/O. Neck
 * actions are the OEM subset; walk/turn (and walk_backward) are the official
 * wide-stance gait actions; stop requests the active gait stop and full rest
 * return. home remains the historical neck-center command. For gait/stop the
 * neck plan count is zero. */
direct_remote_action_result_t direct_remote_parse_action(const char *payload,
                                                          size_t length,
                                                          direct_remote_control_t *out);

/* Byte 02 extension: 0x03 forward, 0x04 backward, 0x05 turn left, 0x06 turn
 * right; each is one cycle of the corresponding gait (walk/turn steps=1).
 * The historical 0x00/0x01/0x02 neck writes stay on their original path. */
bool direct_remote_parse_gait_byte(uint8_t byte, direct_remote_control_t *out);
