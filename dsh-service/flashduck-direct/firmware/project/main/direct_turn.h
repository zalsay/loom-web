#pragma once
#include <stdbool.h>
#include <stdint.h>

/* Single caller for init/line/tick/status: agent task in AI mode. Credentials
 * are owned through duck_port. The optional edu-api token is for USB listen/speak. */
void direct_turn_init(const char *edu_token);
void direct_turn_line(const char *line, bool overflow, bool online);
void direct_turn_tick(bool online);
bool direct_turn_failed(void);
/* Also callable by the audio task: dismiss only the displayed turn failure.
 * Does not cancel or retry a turn, change readiness, or discard any reply. */
void direct_turn_dismiss_failure(void);

/* Audio task -> agent task. Offer only one locally classified utterance in a
 * DUCK_ASR_WAV_SIZE PSRAM buffer (including padding). On true the agent owns
 * it, including wipe/free if offline or busy before starting. No retry. */
bool direct_turn_offer_wake_wav(uint8_t *wav);
/* Authenticated BLE write -> single agent task. Uses the same bounded talk
 * capture as USB, without logging transcript/reply to the USB console. */
bool direct_turn_offer_remote_voice(void);
/* Fresh Back press: queue the last complete PCM only when idle. No network. */
bool direct_turn_offer_remote_replay(void);
/* Exclusive remote-microphone capture, using the same slot as local voice.
 * Finish with NULL to cancel. On true with a WAV, ownership moved to agent. */
bool direct_turn_begin_remote_capture(void);
bool direct_turn_end_remote_capture(uint8_t *wav);
bool direct_turn_remote_capture_active(void);
/* LCD only: submitted WAV queued or being processed by the agent. */
bool direct_turn_wav_pending(void);
bool direct_turn_wake_audio_available(void); /* Advisory: online and idle. */
bool direct_turn_wake_audio_busy(void);      /* Pending or one active turn. */
