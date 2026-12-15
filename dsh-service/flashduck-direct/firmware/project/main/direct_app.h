#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "direct_mode.h"
#include "direct_remote_actions.h"

/* The local gamepad can move only an armed/calibrated neck in hotspot mode. */
bool direct_app_move(uint8_t direction);
/* Authenticated AI-mode remote control. This never broadens USB/model tools. */
bool direct_app_remote_move(uint8_t direction);
bool direct_app_remote_action(const direct_remote_motion_t *motion);
/* G9N9N locomotion is not a neck trajectory. STOP is unconditional. */
typedef enum { DIRECT_DRIVE_STOP, DIRECT_DRIVE_FORWARD, DIRECT_DRIVE_BACKWARD } direct_drive_t;
typedef enum { DIRECT_DRIVE_DISABLED, DIRECT_DRIVE_REJECTED, DIRECT_DRIVE_ACCEPTED } direct_drive_result_t;
direct_drive_result_t direct_app_remote_drive(direct_drive_t command);
/* Offline speech and the physical recovery button. */
bool direct_app_request_mode(direct_mode_t target);
/* Called from the authenticated AP page after checking saved Wi-Fi. */
bool direct_app_start_ai(bool voice_test);

/* Network voice turns are permitted only while the physical board is in AI mode. */
bool direct_app_ai_active(void);
