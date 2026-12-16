/* Connected dog: sole RX owner, serialized by the direct_mic caller. */
#include "direct_mic.h"
#include <string.h>
#include "driver/i2s_pdm.h"
#include "esp_log.h"
#include "esp_timer.h"

#if !CONFIG_IDF_TARGET_ESP32S3 || !defined(WOODEN_DOG_CONNECTED) || defined(WOODEN_DOG_WAKE)
#error "Connected ESP32-S3 PDM capture replaces the standalone wake probe"
#endif

static i2s_chan_handle_t rx;
static bool running;

bool direct_mic_released(void) { return rx == NULL; }

void direct_mic_stop(void)
{
    if (!rx) return;
    if (running) {
        if (i2s_channel_disable(rx) != ESP_OK) {
            ESP_LOGE("dog_mic", "RX disable failed");
            return; /* Keep the handle for a cleanup retry. */
        }
        running = false;
    }
    if (i2s_del_channel(rx) == ESP_OK) rx = NULL;
    else ESP_LOGE("dog_mic", "RX delete failed");
}

esp_err_t direct_mic_start(void)
{
    if (rx) return ESP_ERR_INVALID_STATE;
    i2s_chan_config_t ch = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    ch.dma_desc_num = 6;
    ch.dma_frame_num = 256;
    i2s_chan_handle_t handle = NULL;
    esp_err_t err = i2s_new_channel(&ch, NULL, &handle);
    if (err != ESP_OK) return err;
    rx = handle;
    /* LMD2718: clock both edges at 16 kHz x 128 = 2.048 MHz. */
    i2s_pdm_rx_config_t cfg = {
        .clk_cfg = I2S_PDM_RX_CLK_DEFAULT_CONFIG(DIRECT_MIC_SAMPLE_RATE_HZ),
        .slot_cfg = I2S_PDM_RX_SLOT_PCM_FMT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {.clk = GPIO_NUM_42, .din = GPIO_NUM_14},
    };
    cfg.clk_cfg.dn_sample_mode = I2S_PDM_DSR_16S;
    err = i2s_channel_init_pdm_rx_mode(rx, &cfg);
    if (err == ESP_OK) err = i2s_channel_enable(rx);
    if (err != ESP_OK) direct_mic_stop();
    else running = true;
    return err;
}

esp_err_t direct_mic_read(int16_t *samples, size_t count)
{
    if (!samples || !count || count > DIRECT_MIC_MAX_READ_SAMPLES) return ESP_ERR_INVALID_ARG;
    if (!running) {
        memset(samples, 0, count * sizeof(*samples));
        return ESP_ERR_INVALID_STATE;
    }
    int16_t frames[128][2];
    size_t done = 0;
    const int64_t end = esp_timer_get_time() + 200000 + (int64_t)count * 1000000 / DIRECT_MIC_SAMPLE_RATE_HZ;
    esp_err_t err = ESP_ERR_TIMEOUT;
    while (done < count) {
        int64_t left = end - esp_timer_get_time();
        if (left <= 0) { err = ESP_ERR_TIMEOUT; break; }
        uint32_t wait_ms = left >= 50000 ? 50 : (uint32_t)((left + 999) / 1000);
        size_t bytes = (count - done) * sizeof(*frames);
        if (bytes > sizeof(frames)) bytes = sizeof(frames);
        size_t got = 0;
        err = i2s_channel_read(rx, frames, bytes, &got, wait_ms);
        if (err != ESP_OK && err != ESP_ERR_TIMEOUT) break;
        if (got > bytes || got % sizeof(*frames) || (!got && err == ESP_OK)) { err = ESP_FAIL; break; }
        if (esp_timer_get_time() > end) { err = ESP_ERR_TIMEOUT; break; }
        /* Even a timeout may have consumed complete frames. Use only slot 0. */
        for (size_t i = 0; i < got / sizeof(*frames); ++i) {
            int32_t v = (int32_t)frames[i][0] * 8;
            samples[done++] = (int16_t)(v > INT16_MAX ? INT16_MAX : v < INT16_MIN ? INT16_MIN : v);
        }
    }
    if (done == count) return ESP_OK;
    memset(samples, 0, count * sizeof(*samples));
    return err;
}
