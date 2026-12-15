/* FlashDuck *CAM* carrier, not the similarly named non-camera board. Verified
 * against FlashCat-Jordan/Flashduck @ 9d4316e3f1f7ef693be4d62f4b1aa020a3daedf4:
 *   firmware/voice/main/boards/flashduck/config.h:68-105 (rate/pins)
 *   firmware/voice/main/boards/flashduck/flashduck_robot.cc:399-411 (NoAudioCodecDuplex)
 *   firmware/voice/main/audio/codecs/no_audio_codec.cc:19-75,241-268 (wire format, gain)
 * The board path programs no mic power GPIO, MCLK, I2C codec or analogue gain;
 * it does not identify the microphone silicon. The CAM speaker shares clocks
 * but is NOT driven: do not claim TX/GPIO39 or the camera SCCB bus here.
 */
#include "direct_mic.h"

#include <stdbool.h>
#include <string.h>
#include "driver/i2s_std.h"
#include "esp_log.h"
#include "esp_timer.h"

#if !CONFIG_IDF_TARGET_ESP32S3
#error "FlashDuck CAM PCM capture requires ESP32-S3 (32-bit Philips left-slot RX)"
#endif

enum { DMA_FRAMES = 240, DMA_DESCRIPTORS = 6, CHUNK_WORDS = 120 };
static i2s_chan_handle_t rx;
static bool running;

/* Preserve the upstream arithmetic shift and its *symmetric* clip. This is
 * digital gain: 4 more bits than simply taking the top 16 bits. Do not apply
 * an additional microphone gain or drop the Philips one-bit delay. */
static int16_t pcm16(int32_t raw)
{
    /* floor(raw/4096), including negative values, without assuming a signed
     * right shift implementation; the expression is safe for INT32_MIN. */
    const int32_t v = raw >= 0 ? raw / 4096 : -1 - ((-1 - raw) / 4096);
    return (int16_t)(v > INT16_MAX ? INT16_MAX : v < -INT16_MAX ? -INT16_MAX : v);
}

void direct_mic_stop(void)
{
    if (rx == NULL) return;
    if (running) {
        const esp_err_t e = i2s_channel_disable(rx);
        if (e != ESP_OK) {
            ESP_LOGE("direct_mic", "RX disable failed: %s", esp_err_to_name(e));
            return; /* Retain ownership so cleanup can be retried. */
        }
        running = false;
    }
    const esp_err_t e = i2s_del_channel(rx);
    if (e == ESP_OK) rx = NULL;
    else ESP_LOGE("direct_mic", "RX cleanup failed: %s", esp_err_to_name(e));
}

bool direct_mic_released(void) { return rx == NULL; }

esp_err_t direct_mic_start(void)
{
    if (rx != NULL) return ESP_ERR_INVALID_STATE;
    i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan.dma_desc_num = DMA_DESCRIPTORS;
    chan.dma_frame_num = DMA_FRAMES;
    /* Allocate only RX. ESP32-S3 simplex master supplies both BCLK and WS. */
    i2s_chan_handle_t handle = NULL;
    esp_err_t e = i2s_new_channel(&chan, NULL, &handle);
    if (e != ESP_OK) return e;
    rx = handle;
    i2s_std_config_t std = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(DIRECT_MIC_SAMPLE_RATE_HZ),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = GPIO_NUM_42,
            .ws = GPIO_NUM_40,
            .dout = I2S_GPIO_UNUSED,
            .din = GPIO_NUM_41,
        },
    };
    /* S3's Philips macro defaults to BOTH even for MONO. The board's mic
     * transmits in the left slot: 32 BCLKs/slot, active-low WS, MSB first. */
    std.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;
    e = i2s_channel_init_std_mode(rx, &std);
    if (e == ESP_OK) e = i2s_channel_enable(rx);
    if (e != ESP_OK) {
        direct_mic_stop();
        return e;
    }
    running = true;
    return ESP_OK;
}

esp_err_t direct_mic_read(int16_t *samples, size_t count)
{
    if (!samples || count == 0 || count > DIRECT_MIC_MAX_READ_SAMPLES) return ESP_ERR_INVALID_ARG;
    esp_err_t e = ESP_ERR_INVALID_STATE;
    if (running) {
        int32_t words[CHUNK_WORDS];
        size_t done = 0;
        /* Allow the acquisition duration plus the vendor's 200ms tolerance.
         * IDF applies the timeout per DMA-queue wait, not per complete read;
         * use small blocks and bounded waits instead of passing portMAX_DELAY. */
        const int64_t end_us = esp_timer_get_time() + 200000 + (int64_t)count * 1000000 / DIRECT_MIC_SAMPLE_RATE_HZ;
        while (done < count) {
            const int64_t left_us = end_us - esp_timer_get_time();
            if (left_us <= 0) { e = ESP_ERR_TIMEOUT; break; }
            const uint32_t wait_ms = left_us >= 50000 ? 50u : (uint32_t)((left_us + 999) / 1000);
            const size_t n = (count - done < CHUNK_WORDS) ? count - done : CHUNK_WORDS;
            size_t bytes = 0;
            e = i2s_channel_read(rx, words, n * sizeof(*words), &bytes, wait_ms);
            if (e != ESP_OK && e != ESP_ERR_TIMEOUT) break;
            if (bytes > n * sizeof(*words) || bytes % sizeof(*words) != 0 ||
                (e == ESP_OK && bytes == 0)) { e = ESP_FAIL; break; }
            if (esp_timer_get_time() > end_us) { e = ESP_ERR_TIMEOUT; break; }
            /* A timed-out IDF request may already have consumed whole samples.
             * Keep them rather than losing alignment; only return whole frames. */
            for (size_t i = 0; i < bytes / sizeof(*words); ++i) samples[done++] = pcm16(words[i]);
        }
        if (done == count) return ESP_OK;
    }
    memset(samples, 0, count * sizeof(*samples));
    return e;
}
