#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "duck_voice.h"

/* Legacy transcription takes explicit USB requests only; never call from
 * passive audio. The edu-api USER token stays owned by the caller for the boot.
 * One admitted turn until poll consumes it. */
#define DIRECT_ASR_TEXT_MAX 512u
#define DIRECT_ASR_CAPTURE_MS 4000u
esp_err_t direct_asr_begin(const char *edu_access_token);
/* out must hold DIRECT_ASR_TEXT_MAX+1 bytes. Returns true ONCE per turn;
 * 200 + nonempty text on success; 0 on local failure/cancellation, otherwise
 * actual non-200 server status (including 409/503). Never retries. */
bool direct_asr_poll(char *out, size_t capacity, int *http_status);
/* Same capture slot as listen; caller must hold the port's voice slot.
 * SSE success transfers text after playback and optionally a complete replay clip. */
esp_err_t direct_asr_begin_voice(void);
/* Submit one already captured DUCK_ASR_WAV_SIZE buffer (PSRAM, 16 kHz PCM,
 * DUCK_ASR_SAMPLES including any padding). Ownership transfers on ESP_OK only. */
esp_err_t direct_asr_begin_voice_wav(uint8_t *recording);
/* interrupted distinguishes accepted barge-in from ordinary failure. */
bool direct_asr_poll_voice(duck_voice_result_t **out, int *http_status, bool *interrupted);

/* Internal audio task interface. Only the offline recognizer owns I2S RX. */
esp_err_t direct_asr_init(void);
void direct_asr_source_ready(bool available);
void direct_asr_feed(const int16_t *pcm, size_t count);
void direct_asr_cancel(void);
/* Network loss: cancel unfinished voice work, never discard DONE. */
void direct_asr_cancel_pending_voice(void);
bool direct_asr_hold_for_playback(bool voice_response);
/* Only the voice worker, after confirmed speech during an audible AI reply. */
bool direct_asr_interrupt_playback(void);
/* Expected mic handoff, unlike loss of the capture source. */
void direct_asr_source_paused(void);
void direct_asr_release_playback(void);
