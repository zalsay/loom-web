#!/usr/bin/env python3
"""Exercise connect retry policy independently of radio and DHCP timing."""
import os
from pathlib import Path
import subprocess
import tempfile

main = Path(__file__).resolve().parents[1] / 'project' / 'main'
program = r'''
#include <assert.h>
#include "direct_wifi_link.h"

#define S INT64_C(1000000)
int main(void)
{
    direct_wifi_link_t l = {0};
    assert(!direct_wifi_link_claim(&l, 0)); /* Wait for STA_START. */
    atomic_store(&l.phase, DIRECT_LINK_DOWN);
    assert(direct_wifi_link_claim(&l, 0));
    assert(!direct_wifi_link_claim(&l, 2 * S)); /* No duplicate during handshake. */
    direct_wifi_link_rejected(&l);
    assert(!direct_wifi_link_claim(&l, S - 1));
    assert(direct_wifi_link_claim(&l, S));
    atomic_store(&l.phase, DIRECT_LINK_DHCP);
    direct_wifi_link_rejected(&l); /* Do not overwrite a newer event. */
    assert(!direct_wifi_link_claim(&l, 31 * S));
    assert(direct_wifi_link_got_ip(&l));
    assert(direct_wifi_link_online(&l));
    assert(!direct_wifi_link_claim(&l, 31 * S));
    assert(l.backoff == 0);
    direct_wifi_link_lost_ip(&l);
    assert(!direct_wifi_link_online(&l));
    assert(!direct_wifi_link_claim(&l, 33 * S)); /* DHCP may renew in-place. */
    assert(direct_wifi_link_got_ip(&l));
    assert(!direct_wifi_link_claim(&l, 34 * S));
    atomic_store(&l.phase, DIRECT_LINK_DOWN);
    assert(!direct_wifi_link_got_ip(&l)); /* Reject stale DHCP result. */
    assert(!direct_wifi_link_claim(&l, 34 * S));
    assert(direct_wifi_link_claim(&l, 35 * S));
    for (unsigned retry = 0; retry < 10; ++retry) {
        int64_t deadline = l.retry_at;
        atomic_store(&l.phase, DIRECT_LINK_DOWN);
        assert(!direct_wifi_link_claim(&l, deadline - 1));
        assert(direct_wifi_link_claim(&l, deadline));
    }
    assert(l.backoff == 32);
    return 0;
}
'''

with tempfile.TemporaryDirectory() as tmp:
    src = Path(tmp) / 'test.c'
    exe = Path(tmp) / 'test'
    src.write_text(program)
    subprocess.run([os.environ.get('CC', 'cc'), '-std=c11', '-Wall', '-Wextra', '-Werror',
                    '-I', str(main), str(src), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print('PASS: Wi-Fi start, retry/backoff, no reconnect during association or DHCP, IP loss/recovery')
