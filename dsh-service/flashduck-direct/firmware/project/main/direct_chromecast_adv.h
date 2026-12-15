#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Match a complete local name in a legacy advertisement or scan response.
 * The observed device name is a discovery hint, never an identity check.
 * Do not infer the model from generic HID/ATVV or the manufacturer ID. */
static inline bool direct_chromecast_adv_matches(const uint8_t *data, size_t size)
{
    if (!data && size) return false;
    static const char name[] = "chromecast remote";
    bool matched = false;
    while (size) {
        const size_t len = *data++;
        --size;
        if (!len) break; /* Optional terminator/padding. */
        if (len > size) return false;
        if (data[0] == 0x09 && len == sizeof(name)) { /* Complete Local Name */
            bool equal = true;
            for (size_t i = 0; i < sizeof(name) - 1; ++i) {
                uint8_t ch = data[i + 1];
                if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
                if (ch != (uint8_t)name[i]) { equal = false; break; }
            }
            matched |= equal;
        }
        data += len;
        size -= len;
    }
    return matched;
}
