#include "direct_mode.h"

#include <string.h>

bool direct_peer_id_valid(const uint8_t *peer)
{
    if (!peer || peer[0] > 1u) return false;
    /* Persist a public or static random identity, never an address that rotates. */
    if (peer[0] == 1u && (peer[6] & 0xc0u) != 0xc0u) return false;
    unsigned bits = 0;
    for (unsigned i = 1; i < DIRECT_PEER_ID_SIZE; ++i) bits |= peer[i];
    return bits != 0;
}

void direct_mode_init(direct_mode_state_t *s, const uint8_t *bonded_peer)
{
    *s = (direct_mode_state_t){.mode = DIRECT_AP};
    if (direct_peer_id_valid(bonded_peer)) {
        memcpy(s->peer, bonded_peer, sizeof(s->peer));
        s->mode = DIRECT_BLE;
    }
}

bool direct_mode_start_pairing(direct_mode_state_t *s, uint64_t now_ms, bool motion_idle)
{
    if (s->mode != DIRECT_AP || !motion_idle || now_ms > UINT64_MAX - DIRECT_PAIR_WINDOW_MS) return false;
    s->mode = DIRECT_PAIRING;
    s->deadline_ms = now_ms + DIRECT_PAIR_WINDOW_MS;
    return true;
}

bool direct_mode_can_commit(const direct_mode_state_t *s, uint64_t now_ms, const uint8_t *peer)
{
    return s->mode == DIRECT_PAIRING && now_ms < s->deadline_ms && direct_peer_id_valid(peer);
}

bool direct_mode_pairing_expired(const direct_mode_state_t *s, uint64_t now_ms)
{
    return s->mode == DIRECT_PAIRING && now_ms >= s->deadline_ms;
}

bool direct_mode_peer_allowed(const direct_mode_state_t *s, const uint8_t *peer)
{
    return s->mode == DIRECT_BLE && direct_peer_id_valid(peer) && !memcmp(s->peer, peer, sizeof(s->peer));
}

bool direct_mode_can_move(const direct_mode_state_t *s)
{
    return s->mode == DIRECT_AP || s->mode == DIRECT_BLE;
}
