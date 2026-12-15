#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

/* FlashDuck CAM I²S0 duplex transport for a single AI reply. No network or
 * persistent storage. Voice owns start/read/cut/stop; the reply owner may
 * only write/drain between successful start and its release notification. */
esp_err_t direct_barge_audio_start(void);
/* Call after writer release. After failed start, fallback to simplex only
 * when this idempotent cleanup returns ESP_OK. */
esp_err_t direct_barge_audio_stop(void);

/* 320 samples of echo-cancelled PCM (20 ms), valid until the next read/stop.
 * The cumulative DMA queue wait is at most 90 ms plus tick granularity;
 * saturation/alignment faults return errors, not raw mic or VAD output.
 * `audible` arms only after real speaker PCM and AEC warmup; silence or drain
 * disarms it. After cut, VAD still serves the new utterance, but `audible`
 * remains false. */
esp_err_t direct_barge_audio_read(const int16_t **pcm, size_t *n, bool *vad, bool *audible);

/* One writer. PCM16 is scaled by the same Q16 gain as normal playback. Cut
 * prevents new DMA writes and disables TX while keeping RX clocks running. */
esp_err_t direct_barge_audio_write(const int16_t *pcm, size_t n, int32_t gain_q16);
/* Nominal TX DMA ring duration, not actual queued audio. Writer lease only. */
unsigned direct_barge_audio_dma_us(void);
esp_err_t direct_barge_audio_drain(void);
esp_err_t direct_barge_audio_cut(void);
