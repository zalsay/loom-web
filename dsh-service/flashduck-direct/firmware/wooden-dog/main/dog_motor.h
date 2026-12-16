#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

esp_err_t dog_motor_init(void);
bool dog_motor_local_arm(void);
void dog_motor_link_ready(void);
void dog_motor_link_lost(void);
void dog_motor_local_stop(void);
/* Only the pinned Chromecast HID path may call this, after bond and endpoint checks. */
void dog_motor_hid_report(const uint8_t *value, size_t size);
