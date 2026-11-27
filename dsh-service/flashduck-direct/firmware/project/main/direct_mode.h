#pragma once
#include <stdbool.h>
#include <stdint.h>

#define DIRECT_PAIR_WINDOW_MS 120000u
#define DIRECT_PEER_ID_SIZE 7u

typedef enum { DIRECT_AP, DIRECT_PAIRING, DIRECT_BLE, DIRECT_RESTARTING } direct_mode_t;
typedef struct {
    direct_mode_t mode;
    uint64_t deadline_ms;
    uint8_t peer[DIRECT_PEER_ID_SIZE];
} direct_mode_state_t;

bool direct_peer_id_valid(const uint8_t *peer);
void direct_mode_init(direct_mode_state_t *s, const uint8_t *bonded_peer);
bool direct_mode_start_pairing(direct_mode_state_t *s, uint64_t now_ms, bool motion_idle);
bool direct_mode_can_commit(const direct_mode_state_t *s, uint64_t now_ms, const uint8_t *peer);
bool direct_mode_pairing_expired(const direct_mode_state_t *s, uint64_t now_ms);
bool direct_mode_peer_allowed(const direct_mode_state_t *s, const uint8_t *peer);
bool direct_mode_can_move(const direct_mode_state_t *s);
