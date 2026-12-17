#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "direct_mode.h"
#include "direct_gait.h"
#include "direct_remote_actions.h"

/* The local gamepad can move only an armed/calibrated neck in hotspot mode. */
bool direct_app_move(uint8_t direction);
/* Authenticated AI-mode remote control. This never broadens USB/model tools. */
bool direct_app_remote_move(uint8_t direction);
bool direct_app_remote_action(const direct_remote_control_t *control);
/* Explicit JSON stop: stops an active gait and uses its bounded rest return.
 * It does not cancel a neck trajectory and is not an emergency power stop. */
bool direct_app_remote_stop(void);
/* Link-loss hooks. Each stops only a gait started by that control surface:
 * FlashDuck BLE remote actions or the Chromecast HID arrows. */
void direct_app_remote_control_lost(void);
void direct_app_remote_chromecast_stop(void);
/* Four-direction gait from the Chromecast remote: up=forward, down=backward,
 * left=turn left, right=turn right. STOP always routes to the stop request
 * (it is reported as REJECTED because it does not admit a movement) and asks
 * the gait worker to return legs and neck swing to their calibrated rest.
 * The BLE peripheral reaches the same worker through its action channel and
 * the extended one-byte move values (3..6). */
typedef enum {
    DIRECT_DRIVE_STOP, DIRECT_DRIVE_FORWARD, DIRECT_DRIVE_BACKWARD,
    DIRECT_DRIVE_LEFT, DIRECT_DRIVE_RIGHT,
} direct_drive_t;
typedef enum { DIRECT_DRIVE_DISABLED, DIRECT_DRIVE_REJECTED, DIRECT_DRIVE_ACCEPTED } direct_drive_result_t;
direct_drive_result_t direct_app_remote_drive(direct_drive_t command);
/* Offline speech and the physical recovery button. */
bool direct_app_request_mode(direct_mode_t target);
/* Called from the authenticated AP page after checking saved Wi-Fi. */
bool direct_app_start_ai(bool voice_test);

/* Network voice turns are permitted only while the physical board is in AI mode. */
bool direct_app_ai_active(void);
