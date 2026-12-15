#pragma once
#include <stdbool.h>
#include "duck_voice.h"
#include "esp_err.h"

/* AI-mode owner only: an explicit user turn/speak authorizes exactly one POST.
 * begin copies/validates text before returning. The separately provisioned
 * edu-api user token must remain valid and immutable until completion.
 * ESP_OK = queued, not proof of playback. poll consumes one terminal result;
 * http_status is 0 until headers arrive, may be 200 on a broken stream. */
esp_err_t direct_tts_begin(const char *edu_access_token, const char *text);
/* Voice HTTP worker only. The reader drives playback as frames arrive; the
 * capture must already have been uploaded. Call finish once on all paths. */
typedef struct direct_tts_voice_player direct_tts_voice_player_t;
direct_tts_voice_player_t *direct_tts_voice_begin(int64_t deadline,bool (*running)(int64_t));
esp_err_t direct_tts_voice_write(direct_tts_voice_player_t *,const int16_t *,size_t);
/* Live player only: nominal TX DMA ring duration, not a fill measurement. */
unsigned direct_tts_voice_dma_us(const direct_tts_voice_player_t *);
esp_err_t direct_tts_voice_finish(direct_tts_voice_player_t *,bool success);
/* One voice worker supplies complete 24 kHz PCM16LE blocks (<=3072 bytes).
 * Push copies into a bounded ring; a separate TX task owns resampling/I2S.
 * End once even after a failed push; waits for TX before releasing the mic.
 * A key stops sound, not receipt of the replay clip. */
esp_err_t direct_tts_stream_push(const uint8_t *pcm,size_t bytes,int64_t deadline,bool (*running)(int64_t));
esp_err_t direct_tts_stream_end(bool success,bool *stopped);
/* Borrow a complete 24 kHz clip until poll consumes the result. This is
 * simplex, network-free, and interruptible; unrelated prompts are not cut. */
esp_err_t direct_tts_begin_reply_pcm(const duck_voice_clip_t *clip);
/* A normal interruption returns ESP_OK; actual cleanup errors still fail. */
bool direct_tts_poll_reply_pcm(esp_err_t *result, bool *interrupted);
/* Trusted input task only. True consumes the press, including during teardown. */
bool direct_tts_interrupt_reply_pcm(void);
/* AI-mode local prompts, with no network. Use the clamped level returned
 * by adjust_volume for the percentage announcement. These share one poll
 * slot, separate from USB/voice replies. Success means TX drained and was
 * released, and RX resume was requested. */
esp_err_t direct_tts_begin_prompt(void);
esp_err_t direct_tts_begin_pairing_prompt(void);
esp_err_t direct_tts_begin_volume_prompt(unsigned level);
bool direct_tts_poll_prompt(esp_err_t *result);
/* Voice task only. Adjust the boot-local speaker level by one step; returns
 * the clamped level in percent. Applies to subsequent playback, not MIC. */
unsigned direct_tts_adjust_volume(bool increase);
/* Safe to poll from the LCD task. Starts with the first nonempty PCM block,
 * stays set until TX is drained/stopped (including aborted playback). */
bool direct_tts_playing_pcm(void);
bool direct_tts_busy(void);
bool direct_tts_poll(esp_err_t *result, int *http_status);
