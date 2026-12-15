#pragma once

#include <stdbool.h>
#include <stdatomic.h>
#include <stdint.h>

enum { DIRECT_LINK_STOPPED, DIRECT_LINK_DOWN, DIRECT_LINK_DIALING, DIRECT_LINK_DHCP, DIRECT_LINK_ONLINE };

typedef struct {
    atomic_int phase; /* Wi-Fi/IP event loop and agent worker share this field. */
    int64_t retry_at;
    unsigned backoff; /* Worker only; zero-initialized. */
} direct_wifi_link_t;

static inline bool direct_wifi_link_online(const direct_wifi_link_t *link)
{
    return atomic_load(&link->phase) == DIRECT_LINK_ONLINE;
}

static inline bool direct_wifi_link_claim(direct_wifi_link_t *link, int64_t now)
{
    if (direct_wifi_link_online(link)) {
        link->backoff = 0;
        link->retry_at = now + INT64_C(1000000);
        return false;
    }
    if (now < link->retry_at) return false;
    int expected = DIRECT_LINK_DOWN;
    if (!atomic_compare_exchange_strong(&link->phase, &expected, DIRECT_LINK_DIALING)) return false;
    if (link->backoff < 32) link->backoff = link->backoff ? link->backoff * 2 : 1;
    link->retry_at = now + (int64_t)link->backoff * INT64_C(1000000);
    return true;
}

static inline void direct_wifi_link_rejected(direct_wifi_link_t *link)
{
    /* A newer Wi-Fi event may already have moved the phase. */
    int expected = DIRECT_LINK_DIALING;
    (void)atomic_compare_exchange_strong(&link->phase, &expected, DIRECT_LINK_DOWN);
}

static inline void direct_wifi_link_lost_ip(direct_wifi_link_t *link)
{
    int expected = DIRECT_LINK_ONLINE;
    (void)atomic_compare_exchange_strong(&link->phase, &expected, DIRECT_LINK_DHCP);
}

static inline bool direct_wifi_link_got_ip(direct_wifi_link_t *link)
{
    int expected = DIRECT_LINK_DHCP;
    return atomic_compare_exchange_strong(&link->phase, &expected, DIRECT_LINK_ONLINE);
}
