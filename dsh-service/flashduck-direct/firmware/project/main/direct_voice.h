#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

/* AI mode only. ESP_OK means the local recognizer task was scheduled, not
 * that the microphone or model is ready. Configuration mode never calls this. */
esp_err_t direct_voice_start(void);

/* Shared status: USB cannot interrupt a wake interaction. The LCD only shows
 * the follow-up hint after the local cue has played and RX is ready. */
bool direct_voice_wake_in_progress(void);
bool direct_voice_followup_pending(void);
/* Read-only event word for the on-device LCD; does not acknowledge the event. */
unsigned direct_voice_wake_feedback(void);

/* Playback owner only. The legacy duplex path can request voice-worker-owned
 * I2S after upload. Streaming simplex uses true/NULL; local playback uses false/NULL. Resume
 * after the last duplex hardware access (or after releasing simplex TX). */
esp_err_t direct_voice_pause_for_playback(bool voice_response, bool *duplex);
void direct_voice_resume_after_playback(void);
/* After ASR reports an accepted interruption, returns true once the new WAV
 * is ready (ownership transfers), or capture failed (*wav == NULL). */
bool direct_voice_poll_barge_wav(uint8_t **wav);
void direct_voice_barge_online(bool online);
