#!/usr/bin/env python3
"""Exercise the production Chromecast Report Reference and key parser on the host."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

MAIN = Path(__file__).resolve().parents[1] / "project" / "main"
HARNESS = r'''
#include <assert.h>
#include "direct_chromecast_keys.h"

static const uint8_t neutral[] = {0, 0};
static const uint8_t left[] = {0x44, 0};
static const uint8_t right[] = {0x45, 0};

static void report_reference(void) {
    const uint8_t padded[] = {2, 1, 0};
    const uint8_t input[] = {2, 1};
    assert(direct_cc_keys_report_ref(input, sizeof(input)));
    assert(!direct_cc_keys_report_ref(padded, sizeof(padded)));
    assert(!direct_cc_keys_report_ref(input, 1));
    assert(!direct_cc_keys_report_ref(input, 0));
    assert(!direct_cc_keys_report_ref(NULL, 2));
    for (unsigned n = 0; n <= UINT16_MAX; ++n) {
        const uint8_t value[] = {(uint8_t)n, (uint8_t)(n >> 8)};
        assert(direct_cc_keys_report_ref(value, sizeof(value)) == (n == 0x0102));
    }
}

static void arrows_and_release(void) {
    const struct {
        uint8_t value[2];
        direct_cc_key_t expected;
    } arrows[] = {
        {{0x42, 0}, DIRECT_CC_KEY_UP},
        {{0x43, 0}, DIRECT_CC_KEY_DOWN},
        {{0x44, 0}, DIRECT_CC_KEY_LEFT},
        {{0x45, 0}, DIRECT_CC_KEY_RIGHT},
    };
    direct_cc_keys_t keys = {0};
    assert(direct_cc_keys_input(&keys, neutral, sizeof(neutral)) == DIRECT_CC_KEY_NONE);
    for (size_t i = 0; i < sizeof(arrows) / sizeof(arrows[0]); ++i) {
        const uint8_t *value = arrows[i].value;
        const size_t size = sizeof(arrows[i].value);
        assert(direct_cc_keys_input(&keys, value, size) == arrows[i].expected);
        assert(direct_cc_keys_input(&keys, value, size) == DIRECT_CC_KEY_NONE);
        assert(direct_cc_keys_input(&keys, arrows[(i + 1) % 4].value, size) == DIRECT_CC_KEY_NONE);
        assert(direct_cc_keys_input(&keys, neutral, sizeof(neutral)) == DIRECT_CC_KEY_NONE);
        assert(direct_cc_keys_input(&keys, neutral, sizeof(neutral)) == DIRECT_CC_KEY_NONE);
        assert(direct_cc_keys_input(&keys, value, size) == arrows[i].expected);
        assert(direct_cc_keys_input(&keys, neutral, sizeof(neutral)) == DIRECT_CC_KEY_NONE);
    }
}

static void malformed_reports(void) {
    const uint8_t long_release[] = {0, 0, 0};
    const uint8_t prefixed_left[] = {2, 0x44, 0};
    const uint8_t padded_left[] = {0x44, 0, 0};
    const uint8_t short_left[] = {0x44};
    const struct { const uint8_t *value; size_t size; } invalid[] = {
        {NULL, 2}, {neutral, 0}, {neutral, 1}, {long_release, sizeof(long_release)},
        {prefixed_left, sizeof(prefixed_left)}, {padded_left, sizeof(padded_left)},
        {short_left, sizeof(short_left)},
    };
    direct_cc_keys_t keys = {0};
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        assert(direct_cc_keys_input(&keys, invalid[i].value, invalid[i].size) == DIRECT_CC_KEY_NONE);
        assert(!keys.held);
        assert(direct_cc_keys_input(&keys, left, sizeof(left)) == DIRECT_CC_KEY_LEFT);
        assert(direct_cc_keys_input(&keys, invalid[i].value, invalid[i].size) == DIRECT_CC_KEY_NONE);
        assert(direct_cc_keys_input(&keys, right, sizeof(right)) == DIRECT_CC_KEY_NONE);
        assert(direct_cc_keys_input(&keys, neutral, sizeof(neutral)) == DIRECT_CC_KEY_NONE);
    }
}

static void non_arrow_edges(void) {
    const uint8_t non_arrows[][2] = {
        {0x41, 0},    /* OK */
        {0x78, 0},    /* Netflix */
        {0x24, 2},    /* Back */
        {0, 0x44},    /* Byte-swapped Left */
        {0x44, 1},    /* Same low byte, different usage */
        {0, 1},       /* Nonzero high byte is not a release */
    };
    direct_cc_keys_t keys = {0};
    for (size_t i = 0; i < sizeof(non_arrows) / sizeof(non_arrows[0]); ++i) {
        assert(direct_cc_keys_input(&keys, non_arrows[i], sizeof(non_arrows[i])) ==
               (i == 2 ? DIRECT_CC_KEY_BACK : DIRECT_CC_KEY_OTHER));
        assert(direct_cc_keys_input(&keys, right, sizeof(right)) == DIRECT_CC_KEY_NONE);
        assert(direct_cc_keys_input(&keys, neutral, sizeof(neutral)) == DIRECT_CC_KEY_NONE);
        assert(direct_cc_keys_input(&keys, left, sizeof(left)) == DIRECT_CC_KEY_LEFT);
        assert(direct_cc_keys_input(&keys, non_arrows[i], sizeof(non_arrows[i])) == DIRECT_CC_KEY_NONE);
        assert(direct_cc_keys_input(&keys, right, sizeof(right)) == DIRECT_CC_KEY_NONE);
        assert(direct_cc_keys_input(&keys, neutral, sizeof(neutral)) == DIRECT_CC_KEY_NONE);
    }
}

int main(void) {
    report_reference();
    arrows_and_release();
    malformed_reports();
    non_arrow_edges();
    return 0;
}
'''


def main():
    with tempfile.TemporaryDirectory(prefix="flashduck-chromecast-keys-") as directory:
        tmp = Path(directory)
        source = tmp / "host.c"
        source.write_text(HARNESS)
        exe = tmp / "host"
        subprocess.run([
            *shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall", "-Wextra",
            "-Werror", "-pedantic", "-I", str(MAIN), str(source), "-o", str(exe),
        ], check=True)
        subprocess.run([str(exe)], check=True)
    print("PASS Chromecast keys: exact Input Report Reference, arrow, Back and generic key edges, release and malformed input")


if __name__ == "__main__":
    main()
