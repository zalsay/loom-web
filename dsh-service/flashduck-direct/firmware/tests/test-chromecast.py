#!/usr/bin/env python3
"""Test the narrow, advertisement-only Chromecast Remote name matcher."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

MAIN = Path(__file__).resolve().parents[1] / "project" / "main"
HARNESS = r'''
#include <assert.h>
#include <stdint.h>
#include "direct_chromecast_adv.h"
int main(void) {
    static const uint8_t exact[] = {18, 0x09, 'C','h','r','o','m','e','c','a','s','t',' ','R','e','m','o','t','e'};
    static const uint8_t lower[] = {18, 0x09, 'c','h','r','o','m','e','c','a','s','t',' ','r','e','m','o','t','e'};
    static const uint8_t with_service[] = {3, 0x03, 0x0d, 0x18, 18, 0x09, 'C','h','r','o','m','e','c','a','s','t',' ','R','e','m','o','t','e'};
    static const uint8_t prefix[] = {22, 0x09, 'C','h','r','o','m','e','c','a','s','t',' ','R','e','m','o','t','e',' ','p','r','o'};
    static const uint8_t shortened[] = {18, 0x08, 'C','h','r','o','m','e','c','a','s','t',' ','R','e','m','o','t','e'};
    static const uint8_t generic[] = {3, 0x03, 0x12, 0x18, 3, 0xff, 0xd1, 0x18};
    static const uint8_t malformed[] = {18, 0x09, 'C','h','r'};
    assert(direct_chromecast_adv_matches(exact, sizeof(exact)));
    assert(direct_chromecast_adv_matches(lower, sizeof(lower)));
    assert(direct_chromecast_adv_matches(with_service, sizeof(with_service)));
    assert(!direct_chromecast_adv_matches(prefix, sizeof(prefix)));
    assert(!direct_chromecast_adv_matches(shortened, sizeof(shortened)));
    assert(!direct_chromecast_adv_matches(generic, sizeof(generic)));
    assert(!direct_chromecast_adv_matches(malformed, sizeof(malformed)));
    assert(!direct_chromecast_adv_matches(NULL, 0));
    return 0;
}
'''

def main():
    with tempfile.TemporaryDirectory(prefix="flashduck-chromecast-test-") as d:
        tmp = Path(d)
        source = tmp / "host.c"
        source.write_text(HARNESS)
        exe = tmp / "host"
        subprocess.run([*shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic", "-I", str(MAIN), str(source), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)
    print("PASS Chromecast matcher: exact complete local name only")

if __name__ == "__main__":
    main()
