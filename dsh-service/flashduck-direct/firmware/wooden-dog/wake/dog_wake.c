#include "dog_wake.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#ifdef DOG_MIC_PDM
#include "driver/i2s_pdm.h"
#else
#include "driver/i2s_std.h"
#endif
#include "esp_log.h"
#include "esp_mn_models.h"
#include "esp_mn_speech_commands.h"
#include "esp_partition.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "model_path.h"
#ifdef DOG_WAKE_CUE
#include "dog_audio.h"
#include "driver/usb_serial_jtag.h"
#endif

#define WAKE_WORD "小白小白"
#define WAKE_COMMAND "xiao bai xiao bai"
#define MODEL_LABEL "model"
#define MODEL_NAME "mn6_cn"
static const char *const TAG = "dog_wake";
enum { COMMAND_ID = 1, SAMPLE_HZ = 16000, FRAME_SAMPLES = 512, WINDOW_MS = 10000 };
/* MN6 uses a quantized log cutoff internally. Keep the decoder and the
 * decision floor separate; require sustained activity near the match. */
static const float decoder_threshold = 0.10f, threshold = 0.115f;
#ifdef DOG_WAKE_DIAGNOSTICS
enum { RX_SLOTS = 2 };
static struct {
    int64_t end_us;
    unsigned frames, peak[2], clipped;
    uint32_t magnitude[2];
} levels;
#else
enum { RX_SLOTS = 1 };
#endif

static bool filter_frame(int16_t *pcm)
{
    static int32_t dc_q8;
    static unsigned active, tail;
    uint64_t energy = 0;
    for (unsigned i = 0; i < FRAME_SAMPLES; ++i) {
        dc_q8 += (pcm[i] * 256 - dc_q8) * 39 / 1000;
        const int v = pcm[i] - dc_q8 / 256;
        const int out = v > INT16_MAX ? INT16_MAX : v < INT16_MIN ? INT16_MIN : v;
        pcm[i] = (int16_t)out;
        energy += (uint32_t)(out * out);
    }
    if (energy >= FRAME_SAMPLES * 400u * 400u) {
        if (active < 4) ++active;
        tail = 15;
    } else if (tail && --tail == 0) {
        active = 0;
    }
    return active >= 4;
}

static uint32_t u32le(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* ESP-SR 2.6.2 assumes trusted model offsets. Validate the exact registry
 * assets and bounds before passing the flash partition to its parser. */
static bool packed_mn6_valid(const uint8_t *p, size_t size)
{
    const struct { const char *name; uint32_t bytes, crc; } files[] = {
        {"_MODEL_INFO_", 158, 0x39c55b7a}, {"mn6_index", 4008, 0xa7881bb6},
        {"mn6_data", 3682928, 0x82692bbe}, {"vocab", 6601, 0xbfc59b42},
        {"commands_cn.txt", 7298, 0xb2ca54f7}, {"commands_en.txt", 2350, 0x82002ec1},
    };
    enum { HEADER_SIZE = 4 + 2 * 36 + 6 * 40 };
    if (size < HEADER_SIZE || u32le(p) != 2) return false;
    size_t pos = 4, payload = HEADER_SIZE;
    unsigned seen = 0;
    for (unsigned group = 0; group < 2; ++group) {
        if (pos + 36 > HEADER_SIZE) return false;
        const uint32_t count = u32le(p + pos + 32);
        const bool mn6 = strncmp((const char *)p + pos, MODEL_NAME, 32) == 0;
        if (mn6 ? count != 4 : count != 2 || strncmp((const char *)p + pos, "fst", 32)) return false;
        pos += 36;
        for (uint32_t j = 0; j < count; ++j, pos += 40) {
            if (pos + 40 > HEADER_SIZE) return false;
            const uint32_t offset = u32le(p + pos + 32), bytes = u32le(p + pos + 36);
            if (offset != payload || offset > size || bytes > size - offset) return false;
            unsigned i = mn6 ? 0 : 4, end = mn6 ? 4 : 6;
            while (i < end && strncmp((const char *)p + pos, files[i].name, 32)) ++i;
            if (i == end || (seen & (1u << i)) || bytes != files[i].bytes ||
                esp_rom_crc32_le(0, p + offset, bytes) != files[i].crc) return false;
            seen |= 1u << i;
            payload += bytes;
        }
    }
    return pos == HEADER_SIZE && seen == 0x3f;
}

static esp_err_t validate_models(void)
{
    const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                                           ESP_PARTITION_SUBTYPE_DATA_SPIFFS, MODEL_LABEL);
    if (!part || part->address != 0x210000 || part->size != 0x400000) return ESP_ERR_NOT_FOUND;
    esp_partition_mmap_handle_t handle;
    const void *p;
    esp_err_t err = esp_partition_mmap(part, 0, part->size, ESP_PARTITION_MMAP_DATA, &p, &handle);
    if (err != ESP_OK) return err;
    const bool valid = packed_mn6_valid(p, part->size);
    esp_partition_munmap(handle);
    return valid ? ESP_OK : ESP_ERR_INVALID_CRC;
}

/* MIC only. GPIO14 is always DIN. Never drive the SPK pins in a wake probe. */
static esp_err_t mic_init(i2s_chan_handle_t *rx)
{
    i2s_chan_config_t ch = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    ch.dma_desc_num = 6;
    ch.dma_frame_num = 256;
    esp_err_t err = i2s_new_channel(&ch, NULL, rx);
    if (err != ESP_OK) return err;
#ifdef DOG_MIC_PDM
    /* LMD2718 MIC: I2S0 converts the 2.048 MHz PDM stream to signed PCM16.
     * The optional second slot probes the other clock edge, not a second pin. */
    i2s_pdm_rx_config_t config = {
        .clk_cfg = I2S_PDM_RX_CLK_DEFAULT_CONFIG(SAMPLE_HZ),
        .slot_cfg = I2S_PDM_RX_SLOT_PCM_FMT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,
                                                          (RX_SLOTS == 2 ? I2S_SLOT_MODE_STEREO : I2S_SLOT_MODE_MONO)),
        .gpio_cfg = {.clk = GPIO_NUM_42, .din = GPIO_NUM_14},
    };
    config.clk_cfg.dn_sample_mode = I2S_PDM_DSR_16S;
    err = i2s_channel_init_pdm_rx_mode(*rx, &config);
    if (err == ESP_OK) ESP_LOGI(TAG, "PDM RX CLK=42 DATA=14 PCM16 16000 Hz slots=%d", RX_SLOTS);
#else
    i2s_std_config_t config = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SAMPLE_HZ),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT,
                                                      (RX_SLOTS == 2 ? I2S_SLOT_MODE_STEREO : I2S_SLOT_MODE_MONO)),
        .gpio_cfg = {.mclk = I2S_GPIO_UNUSED, .bclk = GPIO_NUM_42, .ws = GPIO_NUM_41,
                     .dout = I2S_GPIO_UNUSED, .din = GPIO_NUM_14},
    };
    config.slot_cfg.slot_mask = RX_SLOTS == 2 ? I2S_STD_SLOT_BOTH : I2S_STD_SLOT_LEFT;
    err = i2s_channel_init_std_mode(*rx, &config);
#endif
    return err == ESP_OK ? i2s_channel_enable(*rx) : err;
}

#ifdef DOG_MIC_PDM
typedef int16_t mic_word_t;
static inline int32_t mic_gain(mic_word_t raw) { return (int32_t)raw * 8; }
#else
typedef int32_t mic_word_t;
static inline int32_t mic_gain(mic_word_t raw) { return raw / 4096; }
#endif

#ifdef DOG_WAKE_CUE
/* Only the wake task owns the mic and speaker. Poll once per audio frame;
 * a missing host or an incomplete line must never block recognition. */
static bool usb_cue_requested(void)
{
    static char line[6];
    static size_t used;
    uint8_t bytes[64];
    int n = usb_serial_jtag_read_bytes(bytes, sizeof(bytes), 0);
    bool cue = false;
    for (int i = 0; i < n; ++i) {
        if (bytes[i] == '\r' || bytes[i] == '\n') {
            if ((used == 3 && !memcmp(line, "cue", 3)) ||
                (used == 6 && !memcmp(line, "wo zai", 6))) cue = true;
            used = 0;
        } else if (used < sizeof(line)) {
            line[used++] = bytes[i];
        } else {
            used = sizeof(line) + 1; /* discard overlong lines up to EOL */
        }
    }
    return cue;
}

static esp_err_t mic_stop(i2s_chan_handle_t *rx)
{
    if (!rx || !*rx) return ESP_OK;
    esp_err_t err = i2s_channel_disable(*rx);
    if (err != ESP_OK) return err;
    err = i2s_del_channel(*rx);
    if (err == ESP_OK) *rx = NULL;
    return err;
}
#endif

static esp_err_t read_pcm(i2s_chan_handle_t rx, int16_t *pcm)
{
    mic_word_t raw[128 * RX_SLOTS];
#ifdef DOG_WAKE_DIAGNOSTICS
    const bool meter = esp_timer_get_time() < levels.end_us;
#endif
    for (size_t i = 0; i < FRAME_SAMPLES; i += 128) {
        size_t bytes = 0;
        const esp_err_t err = i2s_channel_read(rx, raw, sizeof(raw), &bytes, 40);
        if (err != ESP_OK) return err;
        if (bytes != sizeof(raw)) return ESP_ERR_INVALID_SIZE;
        for (size_t j = 0; j < 128; ++j) {
            const int32_t v = mic_gain(raw[j * RX_SLOTS]);
            pcm[i + j] = (int16_t)(v > INT16_MAX ? INT16_MAX : v < INT16_MIN ? INT16_MIN : v);
#ifdef DOG_WAKE_DIAGNOSTICS
            if (meter) {
                for (unsigned ch = 0; ch < RX_SLOTS; ++ch) {
                    int sample = mic_gain(raw[j * RX_SLOTS + ch]);
                    unsigned mag = sample < 0 ? -sample : sample;
                    if (mag > levels.peak[ch]) levels.peak[ch] = mag;
                    levels.magnitude[ch] += mag > 32768 ? 32768 : mag;
                }
                if (v > INT16_MAX || v < INT16_MIN) ++levels.clipped;
            }
#endif
        }
    }
#ifdef DOG_WAKE_DIAGNOSTICS
    if (meter && ++levels.frames == 32) {
        ESP_LOGI(TAG, "mic mean/peak L=%u/%u R=%u/%u clipped=%u",
                 (unsigned)(levels.magnitude[0] / (32 * FRAME_SAMPLES)), levels.peak[0],
                 (unsigned)(levels.magnitude[1] / (32 * FRAME_SAMPLES)), levels.peak[1], levels.clipped);
        const int64_t end = levels.end_us;
        memset(&levels, 0, sizeof(levels));
        levels.end_us = end;
    }
#endif
    return ESP_OK;
}

static void wake_task(void *arg)
{
    (void)arg;
    srmodel_list_t *models = NULL;
    const esp_mn_iface_t *mn = NULL;
    model_iface_data_t *model = NULL;
    i2s_chan_handle_t rx = NULL;
    bool mic_enabled = false;
    int16_t pcm[FRAME_SAMPLES] = {0};
    const char *stage = "model partition";
    esp_err_t err = validate_models();
    if (err != ESP_OK) goto done;

    stage = "Mandarin model";
    models = esp_srmodel_init(MODEL_LABEL);
    char *name = models ? esp_srmodel_filter(models, ESP_MN_PREFIX, ESP_MN_CHINESE) : NULL;
    if (!name || strcmp(name, MODEL_NAME)) { err = ESP_ERR_NOT_FOUND; goto done; }
    mn = esp_mn_handle_from_name(name);
    if (!mn || !(model = mn->create(name, WINDOW_MS))) { err = ESP_ERR_NO_MEM; goto done; }
    if (mn->get_samp_rate(model) != SAMPLE_HZ || mn->get_samp_chunksize(model) != FRAME_SAMPLES) {
        err = ESP_ERR_INVALID_SIZE;
        goto done;
    }
    stage = "local phrase grammar";
    if (esp_mn_commands_clear() != ESP_OK || esp_mn_commands_add(COMMAND_ID, WAKE_COMMAND) != ESP_OK ||
        esp_mn_commands_update() != NULL) { err = ESP_FAIL; goto done; }
    const esp_mn_phrase_t *phrase = esp_mn_commands_get_from_index(0);
    if (!phrase || !phrase->string || strcmp(phrase->string, WAKE_COMMAND) ||
        phrase->command_id != COMMAND_ID || esp_mn_commands_get_from_index(1)) { err = ESP_FAIL; goto done; }
    (void)mn->set_det_threshold(model, decoder_threshold);
    mn->clean(model);

    stage = "I2S microphone";
    err = mic_init(&rx);
    if (err != ESP_OK) goto done;
    mic_enabled = true;
#ifdef DOG_WAKE_CUE
    usb_serial_jtag_driver_config_t usb = {.rx_buffer_size = 256, .tx_buffer_size = 1024};
    const bool usb_ready = usb_serial_jtag_is_driver_installed() ||
                           usb_serial_jtag_driver_install(&usb) == ESP_OK;
    if (usb_ready) ESP_LOGI(TAG, "USB cue ready: type cue then Enter");
    else ESP_LOGW(TAG, "USB cue unavailable; voice trigger still enabled");
    ESP_LOGI(TAG, "Listening locally for %s (wake cue on GPIO38)", WAKE_WORD);
#else
    ESP_LOGI(TAG, "Listening locally for %s (serial probe only)", WAKE_WORD);
#endif
#ifdef DOG_WAKE_DIAGNOSTICS
    levels.end_us = esp_timer_get_time() + 180000000;
#endif
    int64_t next_log = 0;
    unsigned failures = 0;
    for (;;) {
        err = read_pcm(rx, pcm);
        if (err != ESP_OK) {
            if (++failures >= 3) break;
            mn->clean(model);
            continue;
        }
        failures = 0;
#ifdef DOG_WAKE_CUE
        const bool usb_request = usb_ready && usb_cue_requested();
        bool play = false;
        if (usb_request) {
            if (esp_timer_get_time() < next_log) {
                ESP_LOGW(TAG, "USB cue: busy");
                continue;
            }
            ESP_LOGI(TAG, "USB cue accepted");
            play = true;
        }
#endif
        const bool active = filter_frame(pcm);
        const esp_mn_state_t state = mn->detect(model, pcm);
        if (state == ESP_MN_STATE_DETECTED) {
            const esp_mn_results_t *r = mn->get_results(model);
            const int64_t now = esp_timer_get_time();
#ifdef DOG_WAKE_DIAGNOSTICS
            if (now < levels.end_us && r && r->num > 0 && r->num <= ESP_MN_RESULT_MAX_NUM)
                ESP_LOGI(TAG, "candidate id=%d score=%.3f active=%d", r->command_id[0], r->prob[0], active);
#endif
            if (active && now >= next_log && r && r->num > 0 && r->num <= ESP_MN_RESULT_MAX_NUM &&
                r->command_id[0] == COMMAND_ID && r->prob[0] >= threshold && r->prob[0] <= 1.0f) {
                ESP_LOGI(TAG, "已唤醒：%s", WAKE_WORD);
#ifdef DOG_WAKE_CUE
                play = true;
#endif
                next_log = now + 2000000;
            }
            mn->clean(model);
        } else if (state == ESP_MN_STATE_TIMEOUT) {
            mn->clean(model);
        }
#ifdef DOG_WAKE_CUE
        if (play) {
            mn->clean(model);
            stage = "pause microphone";
            err = mic_stop(&rx);
            if (err != ESP_OK) break;
            mic_enabled = false;
            const esp_err_t cue_err = dog_audio_play_wake();
            if (cue_err != ESP_OK) ESP_LOGW(TAG, "Wake cue unavailable: %s", esp_err_to_name(cue_err));
            stage = "resume microphone";
            err = mic_init(&rx);
            if (err != ESP_OK) break;
            mic_enabled = true;
            if (usb_request) ESP_LOGI(TAG, "USB cue: %s; mic resumed", esp_err_to_name(cue_err));
            next_log = esp_timer_get_time() + 1500000;
            stage = "I2S microphone";
        }
#endif
        /* Yield even if buffered DMA reads stop blocking under CPU load. */
        vTaskDelay(1);
    }

done:
    if (mic_enabled) (void)i2s_channel_disable(rx);
    if (rx) (void)i2s_del_channel(rx);
    if (model) mn->destroy(model);
    if (models) esp_srmodel_deinit(models);
    ESP_LOGW(TAG, "Offline wake disabled (%s: %s)", stage, esp_err_to_name(err));
    vTaskDelete(NULL);
}

esp_err_t dog_wake_start(void)
{
    /* No motor or networking API is a dependency of this component. */
    return xTaskCreatePinnedToCore(wake_task, "dog_wake", 8192, NULL, 3, NULL, 1) == pdPASS
           ? ESP_OK : ESP_ERR_NO_MEM;
}
