#include "direct_voice.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "direct_app.h"
#include "direct_asr.h"
#include "direct_asr_wire.h"
#include "direct_barge_audio.h"
#include "direct_barge_capture.h"
#include "direct_ble.h"
#include "direct_mic.h"
#include "direct_pairing.h"
#include "direct_tts.h"
#include "direct_turn.h"
#include "direct_voice_pack.h"
#include "direct_voice_policy.h"
#include "direct_voice_test.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mn_models.h"
#include "esp_mn_speech_commands.h"
#include "esp_partition.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"
#include "esp_wn_models.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "model_path.h"
#include "sdkconfig.h"

#if !CONFIG_IDF_TARGET_ESP32S3 || !CONFIG_SR_MN_CN_MULTINET6_QUANT || \
    !CONFIG_SR_WN_WN9_XIAOYAXIAOYA_TTS2 || !CONFIG_MODEL_IN_FLASH
#error "FlashDuck voice requires ESP32-S3 and flash-backed WakeNet9 and Mandarin MN6 models"
#endif

#define MODEL_LABEL "model"
#define MODEL_NAME "mn6_cn"
#define MODEL_WINDOW_MS 10000
#define VOICE_SAMPLE_RATE 16000
static const char *const TAG = "duck_voice";
static atomic_flag started = ATOMIC_FLAG_INIT;
typedef enum {
    VOICE_IDLE, VOICE_GREETING, VOICE_SETTLING, VOICE_FOLLOWUP,
    VOICE_VOLUME_FEEDBACK, VOICE_PAIR_FEEDBACK, VOICE_CONTROL_SETTLING,
} voice_phase_t;
static atomic_int phase = ATOMIC_VAR_INIT(VOICE_IDLE);
static atomic_uint wake_feedback;

unsigned direct_voice_wake_feedback(void)
{
    return atomic_load(&wake_feedback);
}

bool direct_voice_wake_in_progress(void)
{
    return atomic_load(&phase) != VOICE_IDLE;
}

bool direct_voice_followup_pending(void)
{
    return atomic_load(&phase) == VOICE_FOLLOWUP;
}

/* Only voice_worker allocates and frees RX or duplex hardware. The TX worker
 * explicitly returns its lease after its last access, including on failure. */
enum { NORMAL, REQUEST_PAUSE, REQUEST_DUPLEX, RX_RELEASED, DUPLEX_ACTIVE, DUPLEX_CLAIMED, REQUEST_RESUME };
static atomic_int playback = ATOMIC_VAR_INIT(NORMAL);
static uint8_t barge_pending, barge_failed;
static _Atomic(uint8_t *) barge_slot;
static atomic_bool barge_online;

typedef struct {
    direct_barge_capture_t capture;
    uint8_t *wav;
    int64_t capture_deadline;
    bool duplex, accepted, complete, failed, logged_armed;
} voice_barge_t;

void direct_voice_barge_online(bool online)
{
    atomic_store(&barge_online, online);
}

static void discard_wav(uint8_t **wav);

bool direct_voice_poll_barge_wav(uint8_t **wav)
{
    if (!wav) return false;
    uint8_t *entry = atomic_load(&barge_slot);
    if (!entry || entry == &barge_pending) return false;
    *wav = entry == &barge_failed ? NULL : entry;
    atomic_store(&barge_slot, NULL);
    return true;
}

static void close_playback_lease(void)
{
    int old = atomic_load(&playback);
    while (old != NORMAL && old != REQUEST_RESUME &&
           !atomic_compare_exchange_weak(&playback, &old, REQUEST_RESUME)) {}
}

esp_err_t direct_voice_pause_for_playback(bool voice_response, bool *duplex)
{
    /* A streaming reply holds the sending slot but keeps the mic paused.
     * Only callers explicitly requesting duplex can arm a new capture. */
    if (duplex) *duplex = false;
    /* A fresh Back press may arrive just after TX teardown. Let the mic
     * owner acknowledge the previous simplex lease before acquiring another. */
    if (!voice_response) {
        const int64_t resume_until = esp_timer_get_time() + INT64_C(2000000);
        while (atomic_load(&playback) == REQUEST_RESUME && direct_app_ai_active()) {
            if (esp_timer_get_time() >= resume_until) return ESP_ERR_TIMEOUT;
            vTaskDelay(pdMS_TO_TICKS(10) + 1);
        }
    }
    if (!direct_app_ai_active() || !direct_asr_hold_for_playback(voice_response)) return ESP_ERR_INVALID_STATE;
    int old = NORMAL;
    if (!atomic_compare_exchange_strong(&playback, &old, voice_response && duplex ? REQUEST_DUPLEX : REQUEST_PAUSE)) {
        direct_asr_release_playback();
        return ESP_ERR_INVALID_STATE;
    }
    const int64_t until = esp_timer_get_time() + INT64_C(2000000);
    do {
        const int state = atomic_load(&playback);
        if (!direct_app_ai_active()) break;
        if (state == RX_RELEASED || state == DUPLEX_ACTIVE) {
            if (duplex) *duplex = state == DUPLEX_ACTIVE;
            return ESP_OK;
        }
        if (state == NORMAL) return ESP_FAIL; /* worker exited */
        vTaskDelay(pdMS_TO_TICKS(10) + 1);
    } while (esp_timer_get_time() < until);
    close_playback_lease();
    return ESP_ERR_TIMEOUT;
}

void direct_voice_resume_after_playback(void)
{
    close_playback_lease();
}

static void complete_barge(voice_barge_t *b, bool success)
{
    if (b->accepted && success && b->complete) {
        atomic_store(&barge_slot, b->wav);
        b->wav = NULL;
    } else if (b->accepted) {
        atomic_store(&barge_slot, &barge_failed);
    }
    discard_wav(&b->wav);
    *b = (voice_barge_t){0};
}

static esp_err_t stop_barge_audio(voice_barge_t *b)
{
    direct_barge_capture_clear(&b->capture);
    free(b->capture.history);
    b->capture.history = NULL;
    if (!b->duplex) return ESP_OK;
    const esp_err_t err = direct_barge_audio_stop();
    if (err == ESP_OK) b->duplex = false;
    return err;
}

static void process_barge(voice_barge_t *b)
{
    const int16_t *pcm = NULL;
    size_t n = 0;
    bool vad = false, audible = false;
    const esp_err_t read = direct_barge_audio_read(&pcm, &n, &vad, &audible);
    if (read != ESP_OK) {
        ESP_LOGW(TAG, "Barge audio disabled: %s", esp_err_to_name(read));
        direct_barge_capture_clear(&b->capture);
        b->failed = true;
        /* An AEC/reference fault disarms recognition, not normal playback.
         * If we already cut TX, the pending follow-up will be discarded. */
        return;
    }
    if (!direct_app_ai_active() || !atomic_load(&barge_online)) {
        direct_barge_capture_clear(&b->capture);
        b->failed = true;
        (void)direct_barge_audio_cut();
        direct_asr_cancel();
        return;
    }
    if (b->accepted) {
        const direct_barge_action_t action = direct_barge_capture_feed(&b->capture, pcm, n, vad);
        b->complete = action == DIRECT_BARGE_READY;
        b->failed = action == DIRECT_BARGE_DROP;
        return;
    }
    /* An EOF/cancellation can return the playback lease during the read. */
    const bool armed = audible && atomic_load(&playback) == DUPLEX_ACTIVE;
    if (armed && !b->logged_armed) {
        b->logged_armed = true;
        ESP_LOGI(TAG, "Barge-in armed during playback");
    }
    if (!direct_barge_capture_observe(&b->capture, pcm, n, vad, armed)) return;
    b->wav = heap_caps_malloc(DUCK_ASR_WAV_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    uint8_t *empty = NULL;
    if (direct_barge_capture_begin(&b->capture, b->wav) &&
        atomic_compare_exchange_strong(&barge_slot, &empty, &barge_pending)) {
        int lease = DUPLEX_ACTIVE;
        if (atomic_compare_exchange_strong(&playback, &lease, DUPLEX_CLAIMED)) {
            if (direct_asr_interrupt_playback()) {
                b->accepted = true;
                b->capture_deadline = esp_timer_get_time() + INT64_C(5000000);
                b->failed = direct_barge_audio_cut() != ESP_OK;
                return;
            }
            lease = DUPLEX_CLAIMED;
            (void)atomic_compare_exchange_strong(&playback, &lease, DUPLEX_ACTIVE);
        }
        atomic_store(&barge_slot, NULL);
    }
    direct_barge_capture_clear(&b->capture);
    discard_wav(&b->wav);
}

static esp_err_t service_playback(const esp_mn_iface_t *mn, model_iface_data_t *model,
                                  bool *mic_open, voice_barge_t *b)
{
    const int requested = atomic_load(&playback);
    if (requested == REQUEST_PAUSE || requested == REQUEST_DUPLEX) {
        direct_asr_source_paused();
        direct_mic_stop();
        if (!direct_mic_released()) return ESP_FAIL; /* Never acknowledge before teardown. */
        *mic_open = false;
        mn->clean(model);
        if (requested == REQUEST_DUPLEX) {
            int16_t *history = heap_caps_malloc(DIRECT_BARGE_PREROLL_SAMPLES * sizeof(*history),
                                                 MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            direct_barge_capture_init(&b->capture, history);
            if (history) {
                b->duplex = true; /* Own even a partially opened transport until cleanup succeeds. */
                const esp_err_t startup = direct_barge_audio_start();
                if (startup != ESP_OK) {
                    ESP_LOGW(TAG, "Barge duplex unavailable: %s", esp_err_to_name(startup));
                    const esp_err_t cleanup = direct_barge_audio_stop();
                    if (cleanup != ESP_OK) return cleanup;
                    b->duplex = false;
                }
            }
            if (!b->duplex) ESP_LOGW(TAG, "Duplex unavailable; this reply will use playback only");
        }
        int old = requested;
        (void)atomic_compare_exchange_strong(&playback, &old, b->duplex ? DUPLEX_ACTIVE : RX_RELEASED);
    }
    const int state = atomic_load(&playback);
    if (b->accepted && (!atomic_load(&barge_online) ||
                        (!b->complete && esp_timer_get_time() >= b->capture_deadline))) b->failed = true;
    if (state == DUPLEX_ACTIVE || state == DUPLEX_CLAIMED ||
        (state == REQUEST_RESUME && b->accepted && !b->complete && !b->failed)) {
        if (!b->failed && !b->complete) process_barge(b);
        else vTaskDelay(1);
        return ESP_OK;
    }
    if (state == RX_RELEASED) {
        vTaskDelay(pdMS_TO_TICKS(10) + 1);
        return ESP_OK;
    }
    esp_err_t err = stop_barge_audio(b);
    if (err != ESP_OK) return err;
    if (!*mic_open) {
        err = direct_mic_start();
        if (err != ESP_OK) return err;
        *mic_open = true;
    }
    mn->clean(model); /* No stale recognizer windows after generated speech. */
    direct_asr_source_ready(true);
    direct_asr_release_playback();
    atomic_store(&playback, NORMAL);
    complete_barge(b, direct_app_ai_active() && !b->failed);
    return ESP_OK;
}

static esp_err_t check_model_partition(void)
{
    const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, MODEL_LABEL);
    if (!part) return ESP_ERR_NOT_FOUND;
    const void *mapped = NULL;
    esp_partition_mmap_handle_t handle;
    esp_err_t err = esp_partition_mmap(part, 0, part->size, ESP_PARTITION_MMAP_DATA, &mapped, &handle);
    if (err != ESP_OK) return err;
    bool valid = direct_voice_pack_valid(mapped, part->size, esp_rom_crc32_le);
    esp_partition_munmap(handle);
    return valid ? ESP_OK : ESP_ERR_INVALID_CRC;
}

static bool install_voice_commands(const esp_mn_iface_t *mn, model_iface_data_t *model)
{
    /* Replace packed sample commands with only our local follow-up grammar. */
    const int count = sizeof(direct_voice_commands) / sizeof(direct_voice_commands[0]);
    if (esp_mn_commands_clear() != ESP_OK) return false;
    for (int i = 0; i < count; ++i) {
        const direct_voice_command_t *cmd = &direct_voice_commands[i];
        if (esp_mn_commands_add(cmd->id, cmd->pinyin) != ESP_OK) return false;
    }
    for (int i = 0; i < count; ++i) {
        const direct_voice_command_t *cmd = &direct_voice_commands[i];
        const esp_mn_phrase_t *phrase = esp_mn_commands_get_from_index(i);
        if (!phrase || !phrase->string || phrase->command_id != cmd->id || strcmp(phrase->string, cmd->pinyin)) return false;
    }
    if (esp_mn_commands_get_from_index(count) != NULL || esp_mn_commands_update() != NULL) return false;
    (void)mn->set_det_threshold(model, DIRECT_VOICE_DECODER_THRESHOLD);
    mn->clean(model);
    return true;
}

static void discard_wav(uint8_t **wav)
{
    if (!*wav) return;
    volatile uint8_t *p = *wav;
    for (size_t i = 0; i < DUCK_ASR_WAV_SIZE; ++i) p[i] = 0;
    free(*wav);
    *wav = NULL;
}

static void voice_worker(void *arg)
{
    (void)arg;
    srmodel_list_t *models = NULL;
    const esp_mn_iface_t *mn = NULL;
    model_iface_data_t *model = NULL, *wake = NULL;
    const esp_wn_iface_t *wn = NULL;
    int16_t *pcm = NULL, *filtered = NULL;
    uint8_t *wav = NULL;
    size_t used = 0, drain = 0;
    unsigned settled = 0, frames = 0;
    direct_voice_activity_t activity = {0};
    direct_voice_followup_t followup = {0};
    voice_barge_t barge = {0};
    bool mic_open = false, was_busy = false, wake_needs_rearm = false;
    int64_t next_log_us = 0;
    const char *stage = "model partition";
    esp_err_t err = check_model_partition();
    if (err != ESP_OK) goto done;
    stage = "mn6_cn init";
    models = esp_srmodel_init(MODEL_LABEL);
    char *name = models ? esp_srmodel_filter(models, ESP_MN_PREFIX, ESP_MN_CHINESE) : NULL;
    if (!name || strcmp(name, MODEL_NAME)) { err = ESP_ERR_NOT_FOUND; goto done; }
    mn = esp_mn_handle_from_name(name);
    if (!mn || !(model = mn->create(name, MODEL_WINDOW_MS))) { err = ESP_ERR_NO_MEM; goto done; }
    stage = "offline wake/control grammar";
    if (!install_voice_commands(mn, model)) { err = ESP_FAIL; goto done; }
    stage = "PCM format";
    const int frame_samples = mn->get_samp_chunksize(model);
    if (mn->get_samp_rate(model) != VOICE_SAMPLE_RATE || frame_samples != DIRECT_VOICE_FRAME_SAMPLES) {
        err = ESP_ERR_INVALID_SIZE;
        goto done;
    }
    stage = "WakeNet9 init";
    name = esp_srmodel_filter(models, ESP_WN_PREFIX, DIRECT_WAKE_MODEL_NAME);
    if (!name || strcmp(name, DIRECT_WAKE_MODEL_NAME)) { err = ESP_ERR_NOT_FOUND; goto done; }
    wn = esp_wn_handle_from_name(name);
    /* In ESP-SR 2.6.2 the PSRAM mode supports WakeNet9; the flash mode is WakeNet10-only. */
    if (!wn || !(wake = wn->create(name, DET_MODE_95))) { err = ESP_ERR_NO_MEM; goto done; }
    stage = "WakeNet9 PCM format";
    const int wake_samples = wn->get_samp_chunksize(wake);
    if (wn->get_samp_rate(wake) != VOICE_SAMPLE_RATE || wn->get_channel_num(wake) != 1 ||
        wn->get_word_num(wake) != 1 || wake_samples <= 0 || wake_samples > VOICE_SAMPLE_RATE / 10) {
        err = ESP_ERR_INVALID_SIZE;
        goto done;
    }
    const int pcm_capacity = wake_samples > frame_samples ? wake_samples : frame_samples;
    pcm = heap_caps_calloc((size_t)pcm_capacity, sizeof(*pcm), MALLOC_CAP_8BIT);
    filtered = heap_caps_malloc((size_t)frame_samples * sizeof(*filtered), MALLOC_CAP_8BIT);
    if (!pcm || !filtered) { err = ESP_ERR_NO_MEM; goto done; }
    stage = "microphone";
    err = direct_mic_start();
    if (err != ESP_OK) goto done;
    mic_open = true;
    direct_asr_source_ready(true);
    ESP_LOGI(TAG, "Listening locally: %s (%s, %d samples/frame); %s for follow-up",
             direct_voice_commands[0].label, DIRECT_WAKE_MODEL_NAME, wake_samples, MODEL_NAME);

    while (direct_app_ai_active()) {
        if (atomic_load(&playback) != NORMAL) {
            activity = (direct_voice_activity_t){0};
            wake_needs_rearm = true;
            err = service_playback(mn, model, &mic_open, &barge);
            if (err != ESP_OK) { stage = "microphone handoff"; goto done; }
            continue; /* No WakeNet/MultiNet or USB capture on playback audio. */
        }
        const voice_phase_t current = atomic_load(&phase);
        const size_t read_samples = (size_t)(current == VOICE_IDLE ? wake_samples : frame_samples);
        err = direct_mic_read(pcm, read_samples);
        if (err != ESP_OK) { stage = "PCM read"; goto done; }
        if (++frames == 8) { frames = 0; vTaskDelay(1); }
        if (!direct_app_ai_active()) break;

        const int64_t now_us = esp_timer_get_time();
        if (current == VOICE_GREETING || current == VOICE_VOLUME_FEEDBACK || current == VOICE_PAIR_FEEDBACK) {
            esp_err_t result;
            if (atomic_load(&playback) == NORMAL && direct_tts_poll_prompt(&result)) {
                settled = 0;
                if (current == VOICE_GREETING) {
                    if (result != ESP_OK) atomic_fetch_or(&wake_feedback, DIRECT_WAKE_FEEDBACK_ERROR);
                    atomic_store(&phase, result == ESP_OK ? VOICE_SETTLING : VOICE_IDLE);
                    ESP_LOGI(TAG, "Wake prompt: %s", esp_err_to_name(result));
                } else {
                    atomic_store(&phase, VOICE_CONTROL_SETTLING);
                    if (current == VOICE_PAIR_FEEDBACK) {
                        direct_pairing_request();
                        ESP_LOGI(TAG, "Pairing prompt: %s", esp_err_to_name(result));
                    } else ESP_LOGI(TAG, "Volume prompt: %s", esp_err_to_name(result));
                }
            }
            continue; /* Never decode or upload our own prompts. */
        }
        if (current == VOICE_SETTLING || current == VOICE_CONTROL_SETTLING) {
            if (++settled >= DIRECT_VOICE_GREETING_DRAIN_FRAMES) {
                activity = (direct_voice_activity_t){0};
                mn->clean(model);
                if (current == VOICE_SETTLING) {
                    followup = (direct_voice_followup_t){.start_by_us = now_us + DIRECT_VOICE_FOLLOWUP_US};
                    atomic_store(&phase, VOICE_FOLLOWUP);
                    ESP_LOGI(TAG, "Voice follow-up open (8s to start)");
                } else {
                    atomic_store(&phase, VOICE_IDLE); /* Need a new wake after local control feedback. */
                }
            }
            continue;
        }

        const bool busy = direct_turn_wake_audio_busy();
        if (busy != was_busy) {
            wake_needs_rearm = true;
            mn->clean(model);
            activity = (direct_voice_activity_t){0};
            was_busy = busy;
        }
        if (current == VOICE_IDLE) {
            if (busy) {
                direct_asr_feed(pcm, read_samples); /* Explicit USB turns only. */
                continue;
            }
            if (atomic_load(&playback) != NORMAL) continue;
            if (wake_needs_rearm) {
                /* ESP-SR 2.6.2's WN9 clean() dereferences an absent queue for
                 * this model. Re-create only when returning to idle, not while
                 * the cue/follow-up exclusively owns the audio path. */
                wn->destroy(wake);
                wake = wn->create(name, DET_MODE_95);
                if (!wake) { stage = "WakeNet9 rearm"; err = ESP_ERR_NO_MEM; goto done; }
                wake_needs_rearm = false;
            }
            /* Give WakeNet continuous mono PCM, without MultiNet's activity gate. */
            if (atomic_load(&playback) == NORMAL && wn->detect(wake, pcm) == WAKENET_DETECTED) {
                wake_needs_rearm = true;
                atomic_store(&phase, VOICE_GREETING);
                /* Recheck after publication: USB admission also claims and
                 * rechecks, so it cannot interrupt an accepted greeting. */
                if (direct_turn_wake_audio_busy()) {
                    atomic_store(&phase, VOICE_IDLE);
                    continue;
                }
                /* Publish the accepted wake before asking I2S to play the cue.
                 * The LCD observes it independently; it never delays playback. */
                const unsigned attempt = (atomic_load(&wake_feedback) & ~DIRECT_WAKE_FEEDBACK_ERROR)
                                         + DIRECT_WAKE_FEEDBACK_STEP;
                atomic_store(&wake_feedback, attempt ? attempt : DIRECT_WAKE_FEEDBACK_STEP);
                ESP_LOGI(TAG, "WakeNet9 detected %s", direct_voice_commands[0].label);
                const esp_err_t cue = direct_tts_begin_prompt();
                if (cue != ESP_OK) {
                    atomic_fetch_or(&wake_feedback, DIRECT_WAKE_FEEDBACK_ERROR);
                    atomic_store(&phase, VOICE_IDLE);
                    ESP_LOGW(TAG, "Wake prompt not started: %s", esp_err_to_name(cue));
                }
            }
            continue;
        }

        if (busy || atomic_load(&playback) != NORMAL) {
            discard_wav(&wav);
            atomic_store(&phase, VOICE_IDLE);
            continue;
        }

        const bool active = direct_voice_frontend(&activity, pcm, filtered);
        /* The 8 s start timeout plus 4 s utterance can exceed MN6's 10 s
         * decode window. Start a fresh window at the first active frame. */
        if (!followup.frames && activity.energetic) mn->clean(model);
        const esp_mn_state_t state = mn->detect(model, filtered);
        int match = DIRECT_VOICE_NO_MATCH;
        if (state == ESP_MN_STATE_DETECTED) {
            const esp_mn_results_t *r = mn->get_results(model);
            if (r && r->num > 0) {
                match = direct_voice_match(active, r->num, r->command_id, r->phrase_id, r->prob);
                if (match || now_us >= next_log_us) {
                    ESP_LOGI(TAG, "Follow-up candidate: id=%d phrase=%d count=%d score=%.6f active=%d match=%d",
                             r->command_id[0], r->phrase_id[0], r->num, (double)r->prob[0], (int)active, match);
                    next_log_us = now_us + INT64_C(1000000);
                }
            }
            mn->clean(model);
        } else if (state == ESP_MN_STATE_TIMEOUT) {
            mn->clean(model);
        } else if (state != ESP_MN_STATE_DETECTING) {
            stage = "decoder"; err = ESP_FAIL; goto done;
        }

        const bool beginning = followup.frames == 0;
        const direct_voice_route_t route = direct_voice_followup(&followup, now_us, activity.energetic, active, match);
        if (followup.frames && beginning && route == DIRECT_VOICE_KEEP) {
            /* Keep only this post-prompt utterance; wake and idle are absent.
             * Zero-fill to match the existing bounded 4 s voice transport. */
            wav = heap_caps_calloc(1, DUCK_ASR_WAV_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (wav) duck_asr_wav_header(wav);
            used = drain = 0;
        }
        if (wav && (route == DIRECT_VOICE_KEEP || route == DIRECT_VOICE_TO_AI)) {
            duck_asr_append(wav, &used, &drain, pcm, (size_t)frame_samples);
        }
        if (route == DIRECT_VOICE_KEEP) continue;
        if (route == DIRECT_VOICE_TO_CONFIG) {
            discard_wav(&wav);
            const bool accepted = direct_app_request_mode(DIRECT_AP);
            if (accepted) direct_asr_cancel();
            ESP_LOGI(TAG, "%s request %s (local)", direct_voice_commands[1].label,
                     accepted ? "accepted" : "ignored");
        } else if (route == DIRECT_VOICE_VOLUME_UP || route == DIRECT_VOICE_VOLUME_DOWN) {
            discard_wav(&wav);
            const bool increase = route == DIRECT_VOICE_VOLUME_UP;
            const unsigned level = direct_tts_adjust_volume(increase);
            ESP_LOGI(TAG, "Speaker volume %s: %u%% (local)", increase ? "up" : "down", level);
            atomic_store(&phase, VOICE_VOLUME_FEEDBACK);
            const esp_err_t cue = direct_tts_begin_volume_prompt(level);
            if (cue == ESP_OK) continue;
            ESP_LOGW(TAG, "Volume prompt not started: %s", esp_err_to_name(cue));
        } else if (route == DIRECT_VOICE_PAIR) {
            discard_wav(&wav);
            ESP_LOGI(TAG, "Binding requested (local)");
            atomic_store(&phase, VOICE_PAIR_FEEDBACK);
            const esp_err_t cue = direct_tts_begin_pairing_prompt();
            if (cue == ESP_OK) continue;
            ESP_LOGW(TAG, "Pairing prompt not started: %s", esp_err_to_name(cue));
            direct_pairing_request(); /* Code can still be shown without audio. */
        } else if (route == DIRECT_VOICE_CHROMECAST) {
            discard_wav(&wav);
            /* Leaving the local result page must not bring back a previous
             * AI request's error. Scan failures have their own result page. */
            direct_turn_dismiss_failure();
            const esp_err_t err = direct_ble_connect_chromecast();
            ESP_LOGI(TAG, "Chromecast connection request (local): %s", esp_err_to_name(err));
        } else if (route == DIRECT_VOICE_TO_AI) {
            const bool queued = wav && direct_turn_offer_wake_wav(wav);
            if (queued) wav = NULL; /* Ownership moved to AI worker. */
            ESP_LOGI(TAG, "Wake voice turn: %s", queued ? "queued" : "unavailable; audio discarded");
        }
        discard_wav(&wav);
        mn->clean(model);
        activity = (direct_voice_activity_t){0};
        atomic_store(&phase, VOICE_IDLE);
    }
    stage = "mode exit";
    err = ESP_OK;

done:
    direct_asr_source_ready(false);
    if (barge.duplex) {
        int lease = atomic_load(&playback);
        if (lease == DUPLEX_ACTIVE || lease == DUPLEX_CLAIMED) {
            (void)direct_barge_audio_cut();
            /* The ASR active callback now fails. Wait for bounded I/O and the
             * player's final release before destroying duplex resources. */
            do {
                vTaskDelay(pdMS_TO_TICKS(10) + 1);
                lease = atomic_load(&playback);
            } while (lease == DUPLEX_ACTIVE || lease == DUPLEX_CLAIMED);
        }
    }
    (void)stop_barge_audio(&barge);
    complete_barge(&barge, false);
    atomic_store(&playback, NORMAL);
    direct_asr_release_playback();
    if (mic_open) direct_mic_stop();
    if (err != ESP_OK && atomic_load(&phase) == VOICE_GREETING) {
        atomic_fetch_or(&wake_feedback, DIRECT_WAKE_FEEDBACK_ERROR);
    }
    atomic_store(&phase, VOICE_IDLE);
    discard_wav(&wav);
    free(filtered);
    free(pcm);
    if (wake) wn->destroy(wake);
    if (model) mn->destroy(model); /* MN6 owns the global command list. */
    if (models) esp_srmodel_deinit(models);
    ESP_LOGI(TAG, "Voice offline (%s: %s)", stage, esp_err_to_name(err));
    atomic_flag_clear(&started);
    vTaskDelete(NULL);
}

esp_err_t direct_voice_start(void)
{
    if (!direct_app_ai_active() || atomic_flag_test_and_set(&started)) return ESP_ERR_INVALID_STATE;
    /* Even a failed ASR mutex allocation must not disable offline escape. */
    if (direct_asr_init() != ESP_OK) ESP_LOGW(TAG, "Explicit audio turns unavailable");
    if (xTaskCreatePinnedToCore(voice_worker, "duck_voice", 8192, NULL, 3, NULL, 1) != pdPASS) {
        atomic_flag_clear(&started);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
