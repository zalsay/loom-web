#pragma once
#include "esp_err.h"

typedef enum {
    DUCK_AGENT_STARTING, DUCK_AGENT_NEED_CONFIG, DUCK_AGENT_CONNECTING,
    DUCK_AGENT_READY, DUCK_AGENT_ERROR, DUCK_AGENT_TURN_ERROR,
} direct_agent_state_t;

/* AI boot only. Returns after scheduling; status is independently observable.
 * Nothing in this subsystem takes GPIO, LCD, microphone or motion authority. */
esp_err_t direct_agent_start(void);
direct_agent_state_t direct_agent_state(void);
