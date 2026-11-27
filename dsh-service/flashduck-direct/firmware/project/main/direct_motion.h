#pragma once
#include <stdbool.h>
#include <stdint.h>

#define DIRECT_PULSE_MIN_US 1000u
#define DIRECT_PULSE_MAX_US 2000u
#define DIRECT_MAX_SPAN_US 250u
#define DIRECT_MOVE_STEPS 35u
#define DIRECT_STEP_MS 20u

typedef struct {
    uint16_t center_us, left_us, right_us;
} direct_calibration_t;

bool direct_calibration_valid(const direct_calibration_t *calibration);
bool direct_target(const direct_calibration_t *calibration, uint8_t direction, uint16_t *target);
uint16_t direct_interpolate(uint16_t from, uint16_t target, unsigned step);
