#!/usr/bin/env python3
"""Host-check the official wide-stance gait equations, limits and pulse maps."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

MAIN = Path(__file__).resolve().parents[1] / 'project' / 'main'
HARNESS = r'''
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "direct_gait.h"

int main(void) {
    direct_gait_plan_t walk, backward, left, right;
    assert(direct_gait_plan_init(&walk, DIRECT_GAIT_WALK, 1, 3));
    assert(direct_gait_plan_init(&backward, DIRECT_GAIT_WALK, -1, 3));
    assert(direct_gait_plan_init(&left, DIRECT_GAIT_TURN, 1, 3));
    assert(direct_gait_plan_init(&right, DIRECT_GAIT_TURN, -1, 3));
    assert(walk.period_ms == 600 && walk.head_swing_deg == 24 && walk.steps == 3);
    assert(walk.amplitude[0] == 44 && walk.amplitude[1] == 44);
    assert(walk.amplitude[2] == 34 && walk.amplitude[3] == 34);
    assert(walk.offset[0] == 25 && walk.offset[1] == -25);
    assert(walk.offset[2] == 5 && walk.offset[3] == -5);
    assert(walk.phase_deg[0] == 0 && walk.phase_deg[1] == 0);
    assert(walk.phase_deg[2] == -108 && walk.phase_deg[3] == -108);
    assert(backward.phase_deg[2] == 108 && backward.phase_deg[3] == 108);
    assert(left.amplitude[0] == 44 && left.amplitude[1] == 0);
    assert(left.amplitude[2] == 34 && left.amplitude[3] == 34);
    assert(left.phase_deg[2] == -108 && left.phase_deg[3] == -108);
    assert(right.amplitude[0] == 0 && right.amplitude[1] == 44);
    assert(right.phase_deg[2] == -108 && right.phase_deg[3] == -108);
    assert(left.direction == 1 && right.direction == -1);
    assert(!direct_gait_plan_init(&walk, (direct_gait_kind_t)9, 1, 1));
    assert(!direct_gait_plan_init(&walk, DIRECT_GAIT_WALK, 1, 0));
    assert(!direct_gait_plan_init(NULL, DIRECT_GAIT_WALK, 1, 1));
    assert(direct_gait_plan_init(&walk, DIRECT_GAIT_WALK, 1, 99) && walk.steps == 10);
    assert(direct_gait_plan_init(&left, DIRECT_GAIT_TURN, 1, 99) && left.steps == 5);
    assert(direct_gait_cycle_samples(&walk) == 20);
    assert(direct_gait_total_ms(&walk) == 10u * 610u + 20u + 1200u + 200u + 300u);
    /* Head phase is zero for both official Walk and Turn. */
    assert(direct_gait_head_delta(&walk, 5) == direct_gait_head_delta(&left, 5));
    assert(direct_gait_head_delta(&walk, 0) == 0);
    assert(direct_gait_head_delta(&walk, 5) == 24);
    assert(direct_gait_head_delta(&walk, 10) == 0);
    for (unsigned i = 0; i < 20; ++i) {
        for (unsigned j = 0; j < 4; ++j) {
            const int a = direct_gait_joint_angle(&walk, j, i);
            assert(a >= 0 && a <= 180);
        }
        const int head = direct_gait_head_delta(&walk, i);
        assert(head >= -24 && head <= 24);
    }
    /* Official sample at phase 0: amplitude*sin(0)+offset+90. */
    assert(direct_gait_joint_angle(&walk, 0, 0) == 115);
    assert(direct_gait_joint_angle(&walk, 1, 0) == 65);
    assert(direct_gait_joint_angle(&walk, 2, 0) == 63);
    assert(direct_gait_joint_angle(&walk, 3, 0) == 53);
    /* Each later cycle restarts the waveform (per-command zero phase). */
    assert(direct_gait_joint_angle(&walk, 0, 20) ==
           direct_gait_joint_angle(&walk, 0, 0));
    /* Rate limiter matches Oscillator::Write: 700 deg/s with a 1 deg floor. */
    assert(direct_gait_limit_angle(90, 120, 30, 700) == 111);
    assert(direct_gait_limit_angle(90, 120, 0, 700) == 91);
    assert(direct_gait_limit_angle(90, 90, 0, 700) == 90);
    assert(direct_gait_limit_angle(90, 120, 1000, 700) == 120);
    /* Cosine easing from/to, exact endpoints. */
    assert(direct_gait_ease_angle(60, 90, 0, 1200) == 60);
    assert(direct_gait_ease_angle(60, 90, 600, 1200) == 74);
    assert(direct_gait_ease_angle(60, 90, 1200, 1200) == 90);
    assert(direct_gait_ease_angle(60, 90, 1300, 1200) == 90);
    assert(direct_gait_ease_angle(60, 90, 600, 0) == 90);

    const direct_servo_calibration_t wide = {1500, 500, 2500};
    assert(direct_servo_calibration_valid(&wide));
    assert(direct_servo_calibration_valid(&(direct_servo_calibration_t){1500, 1000, 2000}));
    assert(!direct_servo_calibration_valid(&(direct_servo_calibration_t){1500, 499, 2500}));
    assert(!direct_servo_calibration_valid(&(direct_servo_calibration_t){1500, 500, 2501}));
    assert(!direct_servo_calibration_valid(&(direct_servo_calibration_t){1000, 1000, 2000}));
    const direct_servo_calibration_t reversed = {1500, 2500, 500};
    assert(direct_servo_calibration_valid(&reversed));
    assert(direct_gait_joint_pulse(&reversed, 0) == 2500);
    assert(direct_gait_joint_pulse(&reversed, 90) == 1500);
    assert(direct_gait_joint_pulse(&reversed, 180) == 500);
    assert(direct_gait_joint_pulse(&reversed, 45) == 2000);
    assert(direct_gait_joint_pulse(&reversed, 135) == 1000);
    const direct_leg_calibration_t legs = {{wide, wide, wide, wide}};
    assert(direct_leg_calibration_valid(&legs));
    assert(!direct_leg_calibration_valid(NULL));
    /* Official mapping preserved exactly for the wide endpoints. */
    assert(direct_gait_joint_pulse(&wide, 0) == 500);
    assert(direct_gait_joint_pulse(&wide, 90) == 1500);
    assert(direct_gait_joint_pulse(&wide, 180) == 2500);
    assert(direct_gait_joint_pulse(&wide, 45) == 1000);
    assert(direct_gait_joint_pulse(&wide, 135) == 2000);
    /* Proportionally map a narrower mechanically tested travel. */
    const direct_servo_calibration_t narrow = {1500, 1100, 1900};
    assert(direct_gait_joint_pulse(&narrow, 0) == 1100);
    assert(direct_gait_joint_pulse(&narrow, 90) == 1500);
    assert(direct_gait_joint_pulse(&narrow, 180) == 1900);
    assert(direct_gait_joint_pulse(&narrow, 45) == 1300);
    assert(direct_gait_joint_pulse(&narrow, 135) == 1700);
    const direct_servo_calibration_t offcenter = {1600, 1100, 1900};
    assert(direct_gait_joint_pulse(&offcenter, 90) == 1600);
    assert(direct_gait_joint_pulse(&offcenter, 0) == 1100);
    assert(direct_gait_joint_pulse(&offcenter, 180) == 1900);
    /* Neck map: center is 135, left is 90 degrees of travel, right 45. */
    assert(direct_gait_neck_pulse(1500, 1600, 1400, 135) == 1500);
    assert(direct_gait_neck_pulse(1500, 1600, 1400, 45) == 1600);
    assert(direct_gait_neck_pulse(1500, 1600, 1400, 180) == 1400);
    assert(direct_gait_neck_pulse(1500, 1600, 1400, 90) == 1550);
    assert(direct_gait_neck_pulse(1500, 1400, 1600, 45) == 1400);
    assert(direct_gait_neck_pulse(1500, 1400, 1600, 180) == 1600);
    assert(direct_gait_neck_pulse(1500, 1600, 1400, 0) == 1600);
    assert(direct_gait_neck_pulse(1500, 1600, 1400, 180) == 1400);
    assert(direct_gait_neck_angle_from_pulse(1500, 1600, 1400, 1500) == 135);
    assert(direct_gait_neck_angle_from_pulse(1500, 1600, 1400, 1600) == 45);
    assert(direct_gait_neck_angle_from_pulse(1500, 1600, 1400, 1400) == 180);
    assert(direct_gait_neck_angle_from_pulse(1500, 1400, 1600, 1400) == 45);
    assert(direct_gait_neck_angle_from_pulse(1500, 1400, 1600, 1600) == 180);
    assert(direct_gait_neck_angle_from_pulse(1500, 1600, 1400, 1200) == 180);
    assert(direct_gait_neck_angle_from_pulse(1500, 1600, 1400, 1900) == 45);
    puts("PASS gait: pinned Walk/Turn plan, head phase, 700 deg/s limiter, cosine home and calibrated pulse maps");
}
'''

def main():
    with tempfile.TemporaryDirectory(prefix='flashduck-gait-') as d:
        root = Path(d)
        (root / 'host.c').write_text(HARNESS)
        binary = root / 'host'
        subprocess.run([
            *shlex.split(os.environ.get('CC', 'cc')), '-std=c11', '-Wall', '-Wextra', '-Werror', '-pedantic',
            '-I', str(MAIN), str(root / 'host.c'), str(MAIN / 'direct_gait.c'), '-lm', '-o', str(binary)
        ], check=True)
        subprocess.run([str(binary)], check=True)

if __name__ == '__main__':
    main()
