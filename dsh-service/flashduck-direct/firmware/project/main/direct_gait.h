#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Four-direction gait shared by the authenticated BLE remote and Chromecast
 * HID arrows. Independent C implementation of the Flashduck wide-stance gait
 * equations and pinned defaults from the local upstream checkout
 * 9d4316e3f1f7ef693be4d62f4b1aa020a3daedf4 (firmware/voice/main/boards/flashduck):
 *   hip_offset 25, hip_amp 44, foot_amp 34, phase_deg 108,
 *   period 600 ms, head_swing 24 degrees, servo rate limit 700 deg/s.
 * Current upstream main changed only those tunable defaults (0/30/29/700/3);
 * the oscillation equations are unchanged. This image keeps the pinned
 * values until per-robot gait tuning is added. Phase starts at zero for each
 * command so the same remote command is deterministic; the official code
 * carries phase across commands. */
#define DIRECT_GAIT_JOINT_COUNT 4u
#define DIRECT_GAIT_HIP_OFFSET 25
#define DIRECT_GAIT_HIP_AMP 44
#define DIRECT_GAIT_FOOT_AMP 34
#define DIRECT_GAIT_PHASE_DEG 108
#define DIRECT_GAIT_PERIOD_MS 600u
#define DIRECT_GAIT_HEAD_SWING 24u
#define DIRECT_GAIT_SAMPLE_MS 30u
#define DIRECT_GAIT_CYCLE_PAUSE_MS 10u
#define DIRECT_GAIT_POST_DELAY_MS 20u
#define DIRECT_GAIT_HOME_MS 1200u
#define DIRECT_GAIT_SETTLE_MS 200u
#define DIRECT_GAIT_LIMIT_DEG_S 700u
#define DIRECT_GAIT_WALK_STEPS_MAX 10u
#define DIRECT_GAIT_TURN_STEPS_MAX 5u
/* Absolute upper bound after the planned cycles; the worker also ends by its
 * own sample count and every stop path homes through the same bounded ramp. */
#define DIRECT_GAIT_CUTOFF_MARGIN_MS 300u

typedef enum {
    DIRECT_GAIT_WALK = 0,
    DIRECT_GAIT_TURN = 1,
} direct_gait_kind_t;

typedef struct {
    direct_gait_kind_t kind;
    /* Official index order: left leg, right leg, left foot, right foot. */
    uint8_t amplitude[DIRECT_GAIT_JOINT_COUNT];
    int8_t offset[DIRECT_GAIT_JOINT_COUNT];
    int16_t phase_deg[DIRECT_GAIT_JOINT_COUNT];
    uint16_t period_ms;
    uint8_t steps;
    int8_t direction; /* +1 forward/left, -1 backward/right */
    uint8_t head_swing_deg;
} direct_gait_plan_t;

typedef struct {
    /* Pulses at the official 0, 90 and 180 degree positions. zero_us may be
     * above full_us when a joint is mounted in the opposite direction. */
    uint16_t center_us, zero_us, full_us;
} direct_servo_calibration_t;

typedef struct {
    direct_servo_calibration_t joint[DIRECT_GAIT_JOINT_COUNT];
} direct_leg_calibration_t;

bool direct_servo_calibration_valid(const direct_servo_calibration_t *servo);
bool direct_leg_calibration_valid(const direct_leg_calibration_t *calibration);

/* Clamps steps like the official named action (walk 1..10, turn 1..5) and
 * treats direction >= 0 as +1. Period is the pinned 600 ms default. */
bool direct_gait_plan_init(direct_gait_plan_t *plan, direct_gait_kind_t kind,
                           int direction, unsigned steps);
unsigned direct_gait_cycle_samples(const direct_gait_plan_t *plan);
/* Gait cycles (with the OEM 10 ms inter-cycle pause), the OEM 20 ms
 * post-execute delay, the official 1200 ms rest return and its 200 ms settle
 * delay, plus a bounded safety margin for the cutoff. */
unsigned direct_gait_total_ms(const direct_gait_plan_t *plan);
/* OEM MoveServos cosine easing between from/to. For home, pass elapsed
 * milliseconds as step and total milliseconds as samples. step >= samples
 * always returns to. Integer truncation matches MoveServos. */
int direct_gait_ease_angle(int from, int to, unsigned step, unsigned samples);

/* sample is a 0-based index over all cycles of this command. The returned
 * angle is the official 0..180 servo position. */
int direct_gait_joint_angle(const direct_gait_plan_t *plan, unsigned joint, unsigned sample);
/* Neck angle delta in degrees around the calibrated forward position. */
int direct_gait_head_delta(const direct_gait_plan_t *plan, unsigned sample);

/* Integer rate limiter compatible with Oscillator::Write. */
int direct_gait_limit_angle(int current, int target, uint32_t elapsed_ms,
                            unsigned limit_deg_s);

/* Map the official 0..180 degree scale proportionally onto the measured
 * travel: 0 -> zero_us, 90 -> center_us, 180 -> full_us. With a standard
 * 500/1500/2500 calibration this is exactly the official
 * 500 + angle*2000/180 pulse mapping. Proportionally reducing to a measured
 * safer travel keeps the gait shape without slamming into mechanical limits.
 * zero_us > full_us selects the opposite direction. */
uint16_t direct_gait_joint_pulse(const direct_servo_calibration_t *servo, int angle_deg);
/* Official neck angles are 45 left, 135 center and 180 right. Map them
 * proportionally from the local center to the measured left and right
 * endpoints, respecting installations where left_us is above center_us.
 * Values outside 45..180 are clamped before mapping. */
uint16_t direct_gait_neck_pulse(uint16_t center_us, uint16_t left_us, uint16_t right_us,
                                int angle_deg);
/* Inverse of the proportional neck mapping, clamped to 45..180, used to
 * start the rate limiter from the current neck pulse. */
int direct_gait_neck_angle_from_pulse(uint16_t center_us, uint16_t left_us,
                                      uint16_t right_us, uint16_t pulse);
