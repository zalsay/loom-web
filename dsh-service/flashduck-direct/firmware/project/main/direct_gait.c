#include "direct_gait.h"

#include <math.h>
#include <string.h>

#define DIRECT_PI 3.14159265358979323846

static uint16_t clamp_u16(int value, uint16_t low, uint16_t high)
{
    if (value < (int)low) return low;
    if (value > (int)high) return high;
    return (uint16_t)value;
}

static int clamp_int(int value, int low, int high)
{
    if (value < low) return low;
    if (value > high) return high;
    return value;
}

static int round_int(double value)
{
    return (int)(value >= 0 ? value + 0.5 : value - 0.5);
}

bool direct_servo_calibration_valid(const direct_servo_calibration_t *servo)
{
    if (!servo) return false;
    const uint16_t low = servo->zero_us < servo->full_us ? servo->zero_us : servo->full_us;
    const uint16_t high = servo->zero_us > servo->full_us ? servo->zero_us : servo->full_us;
    return low >= 500u && high <= 2500u && low < servo->center_us && servo->center_us < high;
}

bool direct_leg_calibration_valid(const direct_leg_calibration_t *calibration)
{
    if (!calibration) return false;
    for (unsigned i = 0; i < DIRECT_GAIT_JOINT_COUNT; ++i)
        if (!direct_servo_calibration_valid(&calibration->joint[i])) return false;
    return true;
}

bool direct_gait_plan_init(direct_gait_plan_t *plan, direct_gait_kind_t kind,
                           int direction, unsigned steps)
{
    if (!plan || (kind != DIRECT_GAIT_WALK && kind != DIRECT_GAIT_TURN)) return false;
    if (!steps) return false;
    const unsigned max_steps = kind == DIRECT_GAIT_TURN ?
                               DIRECT_GAIT_TURN_STEPS_MAX : DIRECT_GAIT_WALK_STEPS_MAX;
    if (steps > max_steps) steps = max_steps;

    direct_gait_plan_t next;
    memset(&next, 0, sizeof(next));
    next.kind = kind;
    next.period_ms = DIRECT_GAIT_PERIOD_MS;
    next.steps = (uint8_t)steps;
    next.direction = direction < 0 ? -1 : 1;
    next.head_swing_deg = DIRECT_GAIT_HEAD_SWING;

    /* Official O = {hip_offset, -hip_offset, 5, -5}; Write adds 90. */
    next.offset[0] = DIRECT_GAIT_HIP_OFFSET;
    next.offset[1] = -DIRECT_GAIT_HIP_OFFSET;
    next.offset[2] = 5;
    next.offset[3] = -5;
    for (unsigned i = 0; i < DIRECT_GAIT_JOINT_COUNT; ++i) {
        next.amplitude[i] = i < 2 ? DIRECT_GAIT_HIP_AMP : DIRECT_GAIT_FOOT_AMP;
        next.phase_deg[i] = 0;
    }
    if (kind == DIRECT_GAIT_WALK) {
        const int16_t phase = (int16_t)(next.direction * -DIRECT_GAIT_PHASE_DEG);
        next.phase_deg[2] = phase;
        next.phase_deg[3] = phase;
    } else {
        /* Turn keeps the official fixed foot phase and selects one hip. */
        next.phase_deg[2] = -DIRECT_GAIT_PHASE_DEG;
        next.phase_deg[3] = -DIRECT_GAIT_PHASE_DEG;
        if (next.direction < 0) {
            next.amplitude[0] = 0;
            next.amplitude[1] = DIRECT_GAIT_HIP_AMP;
        } else {
            next.amplitude[0] = DIRECT_GAIT_HIP_AMP;
            next.amplitude[1] = 0;
        }
    }
    *plan = next;
    return true;
}

unsigned direct_gait_cycle_samples(const direct_gait_plan_t *plan)
{
    if (!plan || plan->period_ms < DIRECT_GAIT_SAMPLE_MS) return 0;
    return plan->period_ms / DIRECT_GAIT_SAMPLE_MS;
}

unsigned direct_gait_total_ms(const direct_gait_plan_t *plan)
{
    if (!plan) return 0;
    return (unsigned)plan->steps * ((unsigned)plan->period_ms + DIRECT_GAIT_CYCLE_PAUSE_MS) +
           DIRECT_GAIT_POST_DELAY_MS + DIRECT_GAIT_HOME_MS + DIRECT_GAIT_SETTLE_MS +
           DIRECT_GAIT_CUTOFF_MARGIN_MS;
}

int direct_gait_ease_angle(int from, int to, unsigned step, unsigned samples)
{
    if (!samples || step >= samples) return to;
    const double t = (double)step / (double)samples;
    const double eased = (1.0 - cos(DIRECT_PI * t)) / 2.0;
    return from + (int)((double)(to - from) * eased);
}

int direct_gait_joint_angle(const direct_gait_plan_t *plan, unsigned joint, unsigned sample)
{
    if (!plan || joint >= DIRECT_GAIT_JOINT_COUNT) return 90;
    const unsigned samples = direct_gait_cycle_samples(plan);
    if (!samples) return 90;
    const double inc = 2.0 * DIRECT_PI / (double)samples;
    const double phase = (double)sample * inc +
                         (double)plan->phase_deg[joint] * DIRECT_PI / 180.0;
    const int pos = round_int((double)plan->amplitude[joint] * sin(phase) +
                              (double)plan->offset[joint]);
    return clamp_int(pos + 90, 0, 180);
}

int direct_gait_head_delta(const direct_gait_plan_t *plan, unsigned sample)
{
    if (!plan || !plan->head_swing_deg) return 0;
    const unsigned samples = direct_gait_cycle_samples(plan);
    if (!samples) return 0;
    const double inc = 2.0 * DIRECT_PI / (double)samples;
    const double amp = (double)(plan->head_swing_deg > 45u ? 45u : plan->head_swing_deg);
    /* Both official Walk and Turn copy phase_diff[NECK] from a leg index whose
     * phase difference is fixed at zero; only the feet carry phase_deg. */
    return clamp_int(round_int(amp * sin((double)sample * inc)), -45, 45);
}

int direct_gait_limit_angle(int current, int target, uint32_t elapsed_ms,
                            unsigned limit_deg_s)
{
    if (target == current) return target;
    if (!limit_deg_s) return target;
    uint64_t limit = ((uint64_t)elapsed_ms * limit_deg_s) / 1000u;
    if (!limit) limit = 1u;
    if (limit > 180u) limit = 180u;
    if (target > current + (int)limit) return current + (int)limit;
    if (target < current - (int)limit) return current - (int)limit;
    return target;
}

uint16_t direct_gait_joint_pulse(const direct_servo_calibration_t *servo, int angle_deg)
{
    if (!servo || !direct_servo_calibration_valid(servo)) return 0;
    angle_deg = clamp_int(angle_deg, 0, 180);
    if (angle_deg <= 90) {
        const int travel = (int)servo->center_us - (int)servo->zero_us;
        return (uint16_t)((int)servo->center_us - (90 - angle_deg) * travel / 90);
    }
    const int travel = (int)servo->full_us - (int)servo->center_us;
    return (uint16_t)((int)servo->center_us + (angle_deg - 90) * travel / 90);
}

uint16_t direct_gait_neck_pulse(uint16_t center_us, uint16_t left_us, uint16_t right_us,
                                int angle_deg)
{
    angle_deg = clamp_int(angle_deg, 45, 180);
    if (angle_deg == 135) return center_us;
    if (angle_deg < 135) {
        const int shift = (int)center_us + (135 - angle_deg) *
            ((int)left_us - (int)center_us) / 90;
        return clamp_u16(shift, (uint16_t)(left_us < center_us ? left_us : center_us),
                         (uint16_t)(left_us > center_us ? left_us : center_us));
    }
    const int shift = (int)center_us + (angle_deg - 135) *
        ((int)right_us - (int)center_us) / 45;
    return clamp_u16(shift, (uint16_t)(right_us < center_us ? right_us : center_us),
                     (uint16_t)(right_us > center_us ? right_us : center_us));
}

int direct_gait_neck_angle_from_pulse(uint16_t center_us, uint16_t left_us,
                                      uint16_t right_us, uint16_t pulse)
{
    if (pulse == center_us) return 135;
    const int left_delta = (int)left_us - (int)center_us;
    const int right_delta = (int)right_us - (int)center_us;
    const int delta = (int)pulse - (int)center_us;
    if ((left_delta > 0 && delta > 0) || (left_delta < 0 && delta < 0)) {
        /* Left travel is 90 degrees (135 -> 45). */
        const int angle = 135 - round_int((double)delta * 90.0 / (double)left_delta);
        return clamp_int(angle, 45, 180);
    }
    /* Right travel is 45 degrees (135 -> 180). */
    const int angle = 135 + round_int((double)delta * 45.0 / (double)right_delta);
    return clamp_int(angle, 45, 180);
}
