#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "direct_hotspot.h"
#include "direct_mode.h"
#include "direct_motion.h"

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
    direct_mode_state_t state;
    const uint8_t peer_a[] = {0, 1, 2, 3, 4, 5, 6};
    const uint8_t peer_b[] = {1, 1, 2, 3, 4, 5, 0xc6};
    const uint8_t peer_rotating[] = {1, 1, 2, 3, 4, 5, 0x46};
    const uint8_t peer_bad_type[] = {2, 1, 2, 3, 4, 5, 6};
    const uint8_t peer_zero[7] = {0};
    assert(direct_peer_id_valid(peer_a) && direct_peer_id_valid(peer_b));
    assert(!direct_peer_id_valid(NULL) && !direct_peer_id_valid(peer_zero));
    assert(!direct_peer_id_valid(peer_rotating) && !direct_peer_id_valid(peer_bad_type));
    direct_mode_init(&state, NULL);
    assert(state.mode == DIRECT_AP && direct_mode_can_move(&state));
    assert(!direct_mode_peer_allowed(&state, peer_a));
    assert(!direct_mode_can_commit(&state, 0, peer_a));
    assert(!direct_mode_start_pairing(&state, 0, false));
    assert(!direct_mode_start_pairing(&state, UINT64_MAX, true));
    assert(direct_mode_start_pairing(&state, 42, true));
    const uint64_t deadline = 42u + DIRECT_PAIR_WINDOW_MS;
    assert(state.mode == DIRECT_PAIRING && !direct_mode_can_move(&state));
    assert(state.deadline_ms == deadline);
    assert(!direct_mode_start_pairing(&state, 43, true));
    assert(!direct_mode_peer_allowed(&state, peer_a));
    assert(!direct_mode_pairing_expired(&state, deadline - 1));
    assert(direct_mode_can_commit(&state, deadline - 1, peer_a));
    assert(!direct_mode_can_commit(&state, deadline - 1, peer_rotating));
    assert(direct_mode_pairing_expired(&state, deadline));
    assert(!direct_mode_can_commit(&state, deadline, peer_a));
    direct_mode_init(&state, peer_a);
    assert(state.mode == DIRECT_BLE && direct_mode_can_move(&state));
    assert(direct_mode_peer_allowed(&state, peer_a));
    assert(!direct_mode_peer_allowed(&state, peer_b));
    assert(!direct_mode_start_pairing(&state, 0, true));
    state.mode = DIRECT_RESTARTING;
    assert(!direct_mode_can_move(&state) && !direct_mode_peer_allowed(&state, peer_a));
    assert(!direct_mode_can_commit(&state, 0, peer_a));
}

int main(void)
{
    assert(strcmp(DIRECT_HOTSPOT_PASSWORD, "66668888") == 0);
    assert(strcmp(DIRECT_HOTSPOT_HOST, "192.168.4.1") == 0);
    test_motion();
    test_mode();
}
