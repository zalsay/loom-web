#pragma once

#include <stddef.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Play the short local “我在” cue through the dedicated wooden-dog speaker bus. */
esp_err_t dog_audio_play_wake(void);
size_t dog_audio_prompt_samples(void);

#ifdef __cplusplus
}
#endif
