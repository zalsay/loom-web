#!/usr/bin/env python3
"""Exercise the allocation-free AI BLE action parser and gait planner on the host."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

MAIN = Path(__file__).resolve().parents[1] / "project" / "main"
HARNESS = r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "direct_remote_actions.h"
static void neck(const char *s, const unsigned char *plan, unsigned count) {
    direct_remote_control_t c = {0};
    assert(direct_remote_parse_action(s, strlen(s), &c) == DIRECT_REMOTE_ACTION_OK);
    assert(c.kind == DIRECT_REMOTE_CONTROL_NECK && c.count == count &&
           !memcmp(c.plan, plan, count));
}
static void gait(const char *s, direct_gait_kind_t kind, int direction, unsigned steps) {
    direct_remote_control_t c = {0};
    assert(direct_remote_parse_action(s, strlen(s), &c) == DIRECT_REMOTE_ACTION_OK);
    assert(c.kind == DIRECT_REMOTE_CONTROL_GAIT && c.count == 0);
    assert(c.gait.kind == kind && c.gait.direction == direction && c.gait.steps == steps);
}
static void stop(const char *s) {
    direct_remote_control_t c = {0};
    assert(direct_remote_parse_action(s, strlen(s), &c) == DIRECT_REMOTE_ACTION_OK);
    assert(c.kind == DIRECT_REMOTE_CONTROL_STOP && c.count == 0);
}
static void bad(const char *s) {
    direct_remote_control_t c;
    assert(direct_remote_parse_action(s, strlen(s), &c) != DIRECT_REMOTE_ACTION_OK);
}
static void byte(uint8_t value, direct_gait_kind_t kind, int direction) {
    direct_remote_control_t c = {0};
    assert(direct_remote_parse_gait_byte(value, &c));
    assert(c.kind == DIRECT_REMOTE_CONTROL_GAIT && c.gait.kind == kind &&
           c.gait.direction == direction && c.gait.steps == 1);
}
int main(void) {
    static const unsigned char left[] = {1}, right[] = {2}, center[] = {0};
    static const unsigned char turn[] = {2,0};
    static const unsigned char shake[] = {0,1,2,1,2,1,2,0};
    static const unsigned char look[] = {0,1,0,2,0};
    neck("{\"action\":\"left\"}", left, 1);
    neck("{ \"action\" : \"right\" }", right, 1);
    neck("{\"action\":\"center\"}", center, 1);
    neck("{\"action\":\"home\"}", center, 1);
    neck("{\"action\":\"head_turn\",\"direction\":-1}", turn, 2);
    neck("{\"action\":\"head_shake\",\"steps\":3}", shake, 8);
    neck("{\"action\":\"look_around\"}", look, 5);
    gait("{\"action\":\"walk\"}", DIRECT_GAIT_WALK, 1, 3);
    gait("{\"action\":\"walk\",\"steps\":10,\"direction\":-1}", DIRECT_GAIT_WALK, -1, 10);
    gait("{\"action\":\"walk_backward\"}", DIRECT_GAIT_WALK, -1, 3);
    gait("{\"action\":\"walk_backward\",\"steps\":2}", DIRECT_GAIT_WALK, -1, 2);
    gait("{\"action\":\"turn\",\"steps\":5,\"direction\":-1}", DIRECT_GAIT_TURN, -1, 5);
    gait("{\"action\":\"turn\",\"direction\":0}", DIRECT_GAIT_TURN, 1, 3);
    stop("{\"action\":\"stop\"}");
    bad("{}");
    bad("{\"action\":\"left\",\"action\":\"right\"}");
    bad("{\"action\":\"head_turn\",\"steps\":1}");
    bad("{\"action\":\"head_shake\",\"direction\":1}");
    bad("{\"action\":\"look_around\",\"steps\":1}");
    bad("{\"action\":\"head_shake\",\"steps\":11}");
    bad("{\"action\":\"head_turn\",\"direction\":2}");
    bad("{\"action\":\"walk_backward\",\"direction\":-1}");
    bad("{\"action\":\"turn\",\"steps\":6}");
    bad("{\"action\":\"walk\",\"steps\":0}");
    bad("{\"action\":\"walk\",\"steps\":20}");
    bad("{\"action\":\"stop\",\"steps\":1}");
    bad("{\"action\":\"left\"} trailing");
    bad("{\"action\":\"l\\u0065ft\"}");
    bad("{\"action\":\"left\",\"x\":1}");
    byte(3, DIRECT_GAIT_WALK, 1);
    byte(4, DIRECT_GAIT_WALK, -1);
    byte(5, DIRECT_GAIT_TURN, 1);
    byte(6, DIRECT_GAIT_TURN, -1);
    for (unsigned b = 0; b <= 2; ++b) {
        direct_remote_control_t c;
        assert(!direct_remote_parse_gait_byte((uint8_t)b, &c));
    }
    for (unsigned b = 7; b < 256; ++b) {
        direct_remote_control_t c;
        assert(!direct_remote_parse_gait_byte((uint8_t)b, &c));
    }
    puts("PASS remote action parser: neck subset, four-direction walk/turn gait, stop, strict JSON and byte extension");
}
'''

def main():
    with tempfile.TemporaryDirectory(prefix="flashduck-remote-actions-") as d:
        root = Path(d)
        (root / "host.c").write_text(HARNESS)
        binary = root / "host"
        subprocess.run([
            *shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic",
            "-I", str(MAIN), str(root / "host.c"), str(MAIN / "direct_remote_actions.c"), "-o", str(binary)
        ], check=True)
        subprocess.run([str(binary)], check=True)

if __name__ == "__main__":
    main()
