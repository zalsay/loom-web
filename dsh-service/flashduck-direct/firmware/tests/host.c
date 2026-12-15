#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "direct_hotspot.h"
#include "direct_mode.h"
#include "direct_motion.h"
#include "direct_voice_test.h"

static void test_motion(void)
{
    const direct_calibration_t normal = {1500, 1375, 1625};
    const direct_calibration_t reversed = {1500, 1625, 1375};
    const direct_calibration_t too_wide = {1500, 1374, 1625};
    const direct_calibration_t wrong_center = {1375, 1375, 1625};
    const direct_calibration_t too_low = {1000, 999, 1030};
    const direct_calibration_t too_high = {1999, 1990, 2001};
    const direct_calibration_t unset = {0};
    uint16_t target;
    assert(direct_calibration_valid(&normal) && direct_calibration_valid(&reversed));
    assert(!direct_calibration_valid(&too_wide) && !direct_calibration_valid(&wrong_center));
    assert(!direct_calibration_valid(&too_low) && !direct_calibration_valid(&too_high));
    assert(!direct_calibration_valid(NULL) && !direct_calibration_valid(&unset));
    assert(direct_target(&normal, 0, &target) && target == normal.center_us);
    assert(direct_target(&reversed, 1, &target) && target == reversed.left_us);
    assert(direct_target(&reversed, 2, &target) && target == reversed.right_us);
    assert(!direct_target(&unset, 0, &target) && !direct_target(&normal, 0, NULL));
    for (unsigned invalid = 3; invalid < 256; ++invalid) assert(!direct_target(&normal, invalid, &target));
    for (int delta = -250; delta <= 250; ++delta) {
        uint16_t previous = 1500;
        const uint16_t end = 1500 + delta;
        assert(direct_interpolate(1500, end, 0) == previous);
        for (unsigned step = 1; step <= DIRECT_MOVE_STEPS; ++step) {
            const uint16_t next = direct_interpolate(1500, end, step);
            const int change = (int)next - previous;
            assert(delta < 0 ? (change <= 0 && change >= -8) : (change >= 0 && change <= 8));
            assert(delta < 0 ? (next >= end && next <= 1500) : (next <= end && next >= 1500));
            previous = next;
        }
        assert(previous == end && direct_interpolate(1500, end, UINT32_MAX) == end);
    }
}

static void test_mode(void)
{
    assert(direct_mode_boot(0) == DIRECT_AP && direct_mode_boot(1) == DIRECT_AI);
    assert(direct_mode_boot(DIRECT_BOOT_AI_VOICE_TEST) == DIRECT_AI);
    for (int bad = 2; bad < 256; ++bad)
        if (bad != DIRECT_BOOT_AI_VOICE_TEST) assert(direct_mode_boot((uint8_t)bad) == DIRECT_AP);
    for (int current = DIRECT_AP; current <= DIRECT_RESTARTING; ++current) {
        assert(direct_mode_can_move(current) == (current == DIRECT_AP));
        for (int wanted = DIRECT_AP; wanted <= DIRECT_RESTARTING; ++wanted) {
            const direct_mode_action_t expected = current > DIRECT_AI || wanted > DIRECT_AI ? DIRECT_MODE_DENY :
                    current == wanted ? DIRECT_MODE_STAY : DIRECT_MODE_SWITCH;
            assert(direct_mode_decide(current, wanted) == expected);
        }
    }
    assert(direct_mode_decide(DIRECT_AP, (direct_mode_t)255) == DIRECT_MODE_DENY);
}

static void test_voice_lcd(void)
{
    direct_voice_test_t test = {0};
    char label[DIRECT_VOICE_TEST_LABEL_CAP];
    direct_voice_test_label(&test, 1000, true, label);
    assert(!label[0]);
    test = (direct_voice_test_t){.phase = DIRECT_VOICE_TEST_QUIET, .until_ms = 21000};
    #define EXPECT(ms, repeat, text) do { \
        direct_voice_test_label(&test, ms, repeat, label); \
        assert(strcmp(label, text) == 0); \
    } while (0)
    EXPECT(1000, false, "QUIET 20S");
    EXPECT(20999, true, "QUIET 1S");
    EXPECT(21000, true, "WAIT QUIET"); /* Earlier hit is not counted as the deliberate utterance. */
    EXPECT(21200, false, "SAY WAKE");
    EXPECT(23000, true, "WAIT 8S");
    EXPECT(29001, false, "WAIT 2S"); /* Display-only; independent of the voice worker. */
    EXPECT(30999, false, "WAIT 1S");
    EXPECT(31000, false, "");
    EXPECT(32500, true, "");
    EXPECT(39000, false, "");
    #undef EXPECT
}

static void test_wake_feedback(void)
{
    direct_wake_feedback_t view = {0};
    assert(!direct_wake_feedback_label(&view, 99, 0));
    const unsigned first = DIRECT_WAKE_FEEDBACK_STEP;
    assert(!strcmp(direct_wake_feedback_label(&view, 100, first), "WAKE OK"));
    assert(!strcmp(direct_wake_feedback_label(&view, 2099, first), "WAKE OK"));
    assert(!direct_wake_feedback_label(&view, 2100, first));
    const unsigned failed = first | DIRECT_WAKE_FEEDBACK_ERROR;
    assert(!strcmp(direct_wake_feedback_label(&view, 2190, failed), "CUE ERROR"));
    assert(!strcmp(direct_wake_feedback_label(&view, 4189, failed), "CUE ERROR"));
    assert(!direct_wake_feedback_label(&view, 4190, failed));
    const unsigned second = first + DIRECT_WAKE_FEEDBACK_STEP;
    assert(!strcmp(direct_wake_feedback_label(&view, 5000, second), "WAKE OK"));
    assert(!direct_wake_feedback_label(&view, 7000, second));
}

int main(void)
{
    assert(strcmp(DIRECT_HOTSPOT_PASSWORD, "66668888") == 0);
    assert(strcmp(DIRECT_HOTSPOT_HOST, "192.168.4.1") == 0);
    test_motion();
    test_mode();
    test_voice_lcd();
    test_wake_feedback();
}
