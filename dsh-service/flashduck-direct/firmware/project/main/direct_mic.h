#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* FlashDuck CAM only, I2S RX only. This module does not start itself, record to
 * storage, send audio anywhere, or control a speaker or servo. One capture task
 * must serialize the entire start/read/stop lifecycle (no concurrent calls). */
#define DIRECT_MIC_SAMPLE_RATE_HZ 16000u
#define DIRECT_MIC_MAX_READ_SAMPLES DIRECT_MIC_SAMPLE_RATE_HZ

esp_err_t direct_mic_start(void);
/* count is in samples, not bytes (1..16000). ESP_OK means exactly count signed
 * mono PCM16 samples. A valid-sized output is zeroed on any acquisition error;
 * do not feed that buffer to a recognizer. The call uses a finite deadline. */
esp_err_t direct_mic_read(int16_t *samples, size_t count);
/* Stop after the last read has returned. Safe to call again after cleanup. */
void direct_mic_stop(void);
/* Check only on the owning RX task, after stop. False forbids a TX handoff. */
bool direct_mic_released(void);

#ifdef __cplusplus
}
#endif
