#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#define DIRECT_VOICE_TEST_LABEL_CAP 20u
#define DIRECT_VOICE_TEST_QUIET_MS 20000u
#define DIRECT_VOICE_TEST_OBSERVE_MS 8000u
#define DIRECT_WAKE_FEEDBACK_MS 2000u
/* Atomic event word: upper bits identify the attempt; bit zero means error. */
#define DIRECT_WAKE_FEEDBACK_ERROR 1u
#define DIRECT_WAKE_FEEDBACK_STEP 2u

typedef struct {
    unsigned last_event;
    uint64_t until_ms;
} direct_wake_feedback_t;

static inline const char *direct_wake_feedback_label(direct_wake_feedback_t *view,
                                                     uint64_t now_ms, unsigned event)
{
    if (event != view->last_event) {
        view->last_event = event;
        view->until_ms = now_ms + DIRECT_WAKE_FEEDBACK_MS;
    }
    if (!event || now_ms >= view->until_ms) return NULL;
    return event & DIRECT_WAKE_FEEDBACK_ERROR ? "CUE ERROR" : "WAKE OK";
}

typedef enum {
    DIRECT_VOICE_TEST_OFF, DIRECT_VOICE_TEST_QUIET, DIRECT_VOICE_TEST_ONCE,
    DIRECT_VOICE_TEST_OBSERVE, DIRECT_VOICE_TEST_DONE,
} direct_voice_test_phase_t;

typedef struct {
    direct_voice_test_phase_t phase;
    uint64_t until_ms;
    bool previous_followup;
} direct_voice_test_t;

/* Presentation only: this never enables, disables, or dispatches speech. */
static inline void direct_voice_test_label(direct_voice_test_t *test, uint64_t now_ms,
                                            bool followup, char out[DIRECT_VOICE_TEST_LABEL_CAP])
{
    const bool first = followup && !test->previous_followup;
    test->previous_followup = followup;
    if (test->phase == DIRECT_VOICE_TEST_QUIET && now_ms >= test->until_ms) {
        test->phase = DIRECT_VOICE_TEST_ONCE;
    }
    if (test->phase == DIRECT_VOICE_TEST_ONCE && first) {
        test->phase = DIRECT_VOICE_TEST_OBSERVE;
        test->until_ms = now_ms + DIRECT_VOICE_TEST_OBSERVE_MS;
    } else if (test->phase == DIRECT_VOICE_TEST_OBSERVE && now_ms >= test->until_ms) {
        test->phase = DIRECT_VOICE_TEST_DONE;
    }
    switch (test->phase) {
    case DIRECT_VOICE_TEST_QUIET:
    case DIRECT_VOICE_TEST_OBSERVE: {
        const unsigned seconds = (unsigned)((test->until_ms - now_ms + 999u) / 1000u);
        snprintf(out, DIRECT_VOICE_TEST_LABEL_CAP, "%s %uS",
                 test->phase == DIRECT_VOICE_TEST_QUIET ? "QUIET" : "WAIT", seconds);
        break;
    }
    case DIRECT_VOICE_TEST_ONCE:
        snprintf(out, DIRECT_VOICE_TEST_LABEL_CAP, "%s", followup ? "WAIT QUIET" : "SAY WAKE");
        break;
    default:
        out[0] = '\0';
        break;
    }
}
