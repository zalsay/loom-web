#pragma once

#include "direct_chromecast_keys.h"

#define DOG_PULSE_US 1000000 /* Maximum per fresh UP; release can cut it short. */
#define DOG_MIN_START_INTERVAL_US INT64_C(500000)
#define DOG_ARM_WINDOW_US INT64_C(15000000)

typedef struct {
    int64_t armed_until;
    int64_t next_start;
    bool neutral;
} dog_policy_t;

typedef enum { DOG_NO_CHANGE, DOG_STOP, DOG_PULSE } dog_decision_t;

static inline dog_decision_t dog_disarm(dog_policy_t *p)
{
    p->armed_until = 0;
    p->neutral = false;
    return DOG_STOP;
}

static inline void dog_arm(dog_policy_t *p, int64_t now)
{
    (void)dog_disarm(p);
    p->armed_until = now + DOG_ARM_WINDOW_US;
}

static inline dog_decision_t dog_report(dog_policy_t *p, const uint8_t *v, size_t n, int64_t now)
{
    if (!v || n != 2 || !p->armed_until || now >= p->armed_until) return dog_disarm(p);
    const direct_cc_key_t key = direct_cc_key_usage(v);
    if (key == DIRECT_CC_KEY_DOWN || key == DIRECT_CC_KEY_BACK) return dog_disarm(p);
    if (key == DIRECT_CC_KEY_NONE) {
        p->neutral = true;
        return DOG_STOP;
    }
    /* Every nonzero snapshot consumes neutral, even during cooldown. A
     * different usage ends UP but is not itself a release for the next UP. */
    const bool fresh = p->neutral;
    p->neutral = false;
    if (key != DIRECT_CC_KEY_UP) return DOG_STOP;
    if (!fresh || now < p->next_start ||
        p->armed_until - now < DOG_PULSE_US) return DOG_NO_CHANGE;
    p->next_start = now + DOG_MIN_START_INTERVAL_US;
    return DOG_PULSE;
}
