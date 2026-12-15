#include "direct_mode.h"

direct_mode_t direct_mode_boot(uint8_t saved)
{
    /* No legacy peer record, bad value or future mode can auto-start an agent. */
    return saved == DIRECT_AI || saved == DIRECT_BOOT_AI_VOICE_TEST ? DIRECT_AI : DIRECT_AP;
}

direct_mode_action_t direct_mode_decide(direct_mode_t current, direct_mode_t requested)
{
    if ((current != DIRECT_AP && current != DIRECT_AI) ||
        (requested != DIRECT_AP && requested != DIRECT_AI)) return DIRECT_MODE_DENY;
    return current == requested ? DIRECT_MODE_STAY : DIRECT_MODE_SWITCH;
}

bool direct_mode_can_move(direct_mode_t mode) { return mode == DIRECT_AP; }
