#pragma once

#include <stdbool.h>
#include <stdint.h>

struct os_mbuf;

/* The LCD task can poll the latest trusted press. Returns NULL after expiry. */
const char *direct_cc_input_feedback(uint64_t now_ms);

/* The other calls (including the guard) run on the NimBLE host. Start only after
 * committing the confirmed central bond. Reset as soon as that link retires. */
void direct_cc_input_init(void);
void direct_cc_input_start(uint16_t conn, uint16_t hid_start, uint16_t hid_end,
                           bool (*trusted)(uint16_t));
void direct_cc_input_reset(void);
void direct_cc_input_receive(uint16_t conn, uint16_t attr, bool indication,
                             const struct os_mbuf *payload);
