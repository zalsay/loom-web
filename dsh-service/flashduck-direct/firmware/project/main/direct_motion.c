#include "direct_motion.h"

bool direct_calibration_valid(const direct_calibration_t *c)
{
    if (!c) return false;
    const uint16_t low = c->left_us < c->right_us ? c->left_us : c->right_us;
    const uint16_t high = c->left_us > c->right_us ? c->left_us : c->right_us;
    return low >= DIRECT_PULSE_MIN_US && high <= DIRECT_PULSE_MAX_US &&
           low < c->center_us && c->center_us < high && high - low <= (int)DIRECT_MAX_SPAN_US;
}

bool direct_target(const direct_calibration_t *c, uint8_t direction, uint16_t *target)
{
    if (!target || !direct_calibration_valid(c)) return false;
    switch (direction) {
        case 0: *target = c->center_us; return true;
        case 1: *target = c->left_us; return true;
        case 2: *target = c->right_us; return true;
        default: return false;
    }
}

uint16_t direct_interpolate(uint16_t from, uint16_t target, unsigned step)
{
    if (step >= DIRECT_MOVE_STEPS) return target;
    const int32_t delta = (int32_t)target - from;
    return (uint16_t)((int32_t)from + delta * (int32_t)step / (int32_t)DIRECT_MOVE_STEPS);
}
