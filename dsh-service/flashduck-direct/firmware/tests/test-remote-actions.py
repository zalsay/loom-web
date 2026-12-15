#!/usr/bin/env python3
"""Exercise the allocation-free AI BLE OEM action parser on the host."""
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
static void ok(const char *s, const unsigned char *plan, unsigned count) {
    direct_remote_motion_t m = {0};
    assert(direct_remote_parse_action(s, strlen(s), &m) == DIRECT_REMOTE_ACTION_OK);
    assert(m.count == count && !memcmp(m.plan, plan, count));
}
static void bad(const char *s) {
    direct_remote_motion_t m;
    assert(direct_remote_parse_action(s, strlen(s), &m) != DIRECT_REMOTE_ACTION_OK);
}
int main(void) {
    static const unsigned char left[] = {1}, right[] = {2}, center[] = {0};
    static const unsigned char turn[] = {2,0};
    static const unsigned char shake[] = {0,1,2,1,2,1,2,0};
    static const unsigned char look[] = {0,1,0,2,0};
    ok("{\"action\":\"left\"}", left, 1);
    ok("{ \"action\" : \"right\" }", right, 1);
    ok("{\"action\":\"center\"}", center, 1);
    ok("{\"action\":\"head_turn\",\"direction\":-1}", turn, 2);
    ok("{\"action\":\"head_shake\",\"steps\":3}", shake, 8);
    ok("{\"action\":\"look_around\"}", look, 5);
    bad("{}");
    bad("{\"action\":\"walk\"}");
    bad("{\"action\":\"left\",\"action\":\"right\"}");
    bad("{\"action\":\"head_turn\",\"steps\":1}");
    bad("{\"action\":\"head_shake\",\"direction\":1}");
    bad("{\"action\":\"look_around\",\"steps\":1}");
    bad("{\"action\":\"head_shake\",\"steps\":11}");
    bad("{\"action\":\"head_turn\",\"direction\":2}");
    bad("{\"action\":\"left\"} trailing");
    bad("{\"action\":\"l\\u0065ft\"}");
    bad("{\"action\":\"left\",\"x\":1}");
    puts("PASS remote action parser: OEM neck subset and strict JSON bounds");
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
