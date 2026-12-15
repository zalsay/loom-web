#include "direct_remote_actions.h"

#include <stdbool.h>
#include <string.h>

/* This wire format is a flat JSON object with literal ASCII identifiers and
 * bounded decimal integers. Don't allocate or accept escape/number aliases. */
typedef struct { const char *p, *end; } cursor_t;

static void space(cursor_t *c)
{
    while (c->p < c->end && (*c->p == ' ' || *c->p == '\t' ||
           *c->p == '\r' || *c->p == '\n')) ++c->p;
}

static bool take(cursor_t *c, char ch)
{
    space(c);
    if (c->p == c->end || *c->p != ch) return false;
    ++c->p;
    return true;
}

static bool ident(cursor_t *c, char out[24])
{
    if (!take(c, '"')) return false;
    size_t n = 0;
    while (c->p < c->end && ((*c->p >= 'a' && *c->p <= 'z') || *c->p == '_')) {
        if (n == 23) return false;
        out[n++] = *c->p++;
    }
    if (!n || c->p == c->end || *c->p++ != '"') return false;
    out[n] = 0;
    return true;
}

static bool integer(cursor_t *c, int *out)
{
    space(c);
    const bool negative = c->p < c->end && *c->p == '-';
    if (negative) ++c->p;
    if (c->p == c->end || *c->p < '0' || *c->p > '9') return false;
    const bool zero = *c->p == '0';
    int v = 0;
    do {
        if (v > 10) return false;
        v = v * 10 + (*c->p++ - '0');
    } while (!zero && c->p < c->end && *c->p >= '0' && *c->p <= '9');
    *out = negative ? -v : v;
    return true;
}

direct_remote_action_result_t direct_remote_parse_action(const char *payload, size_t length,
                                                         direct_remote_motion_t *out)
{
    enum { ACTION = 1, DIRECTION = 2, STEPS = 4 };
    if (!payload || !out || !length || length > DIRECT_REMOTE_ACTION_MAX) return DIRECT_REMOTE_ACTION_INVALID;
    cursor_t c = {payload, payload + length};
    char action[24], key[24];
    int direction = 1, steps = 3;
    unsigned fields = 0;
    if (!take(&c, '{')) return DIRECT_REMOTE_ACTION_INVALID;
    do {
        if (!ident(&c, key) || !take(&c, ':')) return DIRECT_REMOTE_ACTION_INVALID;
        if (!strcmp(key, "action")) {
            if ((fields & ACTION) || !ident(&c, action)) return DIRECT_REMOTE_ACTION_INVALID;
            fields |= ACTION;
        } else if (!strcmp(key, "direction")) {
            if ((fields & DIRECTION) || !integer(&c, &direction) || direction < -1 || direction > 1)
                return DIRECT_REMOTE_ACTION_INVALID;
            fields |= DIRECTION;
        } else if (!strcmp(key, "steps")) {
            if ((fields & STEPS) || !integer(&c, &steps) || steps < 1 || steps > DIRECT_REMOTE_STEPS_MAX)
                return DIRECT_REMOTE_ACTION_INVALID;
            fields |= STEPS;
        } else return DIRECT_REMOTE_ACTION_INVALID;
    } while (take(&c, ','));
    if (!(fields & ACTION) || !take(&c, '}')) return DIRECT_REMOTE_ACTION_INVALID;
    space(&c);
    if (c.p != c.end) return DIRECT_REMOTE_ACTION_INVALID;

    direct_remote_motion_t motion = {0};
    if (!strcmp(action, "head_turn")) {
        if (fields & STEPS) return DIRECT_REMOTE_ACTION_INVALID;
        /* OEM: negative = right; nonnegative = left, then auto-home. */
        motion.plan[motion.count++] = direction < 0 ? 2 : 1;
        motion.plan[motion.count++] = 0;
    } else if (!strcmp(action, "head_shake")) {
        if (fields & DIRECTION) return DIRECT_REMOTE_ACTION_INVALID;
        motion.plan[motion.count++] = 0;
        for (int i = 0; i < steps; ++i) {
            motion.plan[motion.count++] = 1;
            motion.plan[motion.count++] = 2;
        }
        motion.plan[motion.count++] = 0;
    } else if (!strcmp(action, "look_around")) {
        if (fields != ACTION) return DIRECT_REMOTE_ACTION_INVALID;
        motion = (direct_remote_motion_t){.count = 5, .plan = {0, 1, 0, 2, 0}};
    } else if (!strcmp(action, "home") || !strcmp(action, "center") ||
               !strcmp(action, "left") || !strcmp(action, "right")) {
        if (fields != ACTION) return DIRECT_REMOTE_ACTION_INVALID;
        motion.count = 1;
        motion.plan[0] = !strcmp(action, "left") ? 1 : !strcmp(action, "right") ? 2 : 0;
    } else return DIRECT_REMOTE_ACTION_UNSUPPORTED;
    *out = motion;
    return DIRECT_REMOTE_ACTION_OK;
}
