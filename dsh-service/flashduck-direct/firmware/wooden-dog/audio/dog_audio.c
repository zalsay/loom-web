#include "dog_audio.h"

#include <stdint.h>
#include <stdbool.h>
#include "driver/i2s_std.h"
#include "esp_log.h"

#define DOG_AUDIO_PORT I2S_NUM_1
#define DOG_AUDIO_BCLK GPIO_NUM_41
#define DOG_AUDIO_WS GPIO_NUM_1
#define DOG_AUDIO_DOUT GPIO_NUM_38
#define DOG_AUDIO_RATE 16000
#define DOG_AUDIO_CHUNK 256

static const char *const TAG = "dog_audio";
static const int16_t wake_prompt[] = {
#include "../../project/main/direct_prompt_wo_zai.inc"
};

size_t dog_audio_prompt_samples(void)
{
    return sizeof(wake_prompt) / sizeof(wake_prompt[0]);
}

static esp_err_t stop_tx(i2s_chan_handle_t *tx, bool enabled)
{
    esp_err_t err = ESP_OK;
    if (!tx || !*tx) return ESP_OK;
    if (enabled) err = i2s_channel_disable(*tx);
    esp_err_t del = i2s_del_channel(*tx);
    *tx = NULL;
    return err != ESP_OK ? err : del;
}

esp_err_t dog_audio_play_wake(void)
{
    i2s_chan_handle_t tx = NULL;
    bool enabled = false;
    const i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(DOG_AUDIO_PORT, I2S_ROLE_MASTER);
    esp_err_t err = i2s_new_channel(&channel, &tx, NULL);
    if (err != ESP_OK) return err;

    i2s_std_config_t config = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(DOG_AUDIO_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT,
                                                         I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = DOG_AUDIO_BCLK,
            .ws = DOG_AUDIO_WS,
            .dout = DOG_AUDIO_DOUT,
            .din = I2S_GPIO_UNUSED,
        },
    };
    config.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;
    err = i2s_channel_init_std_mode(tx, &config);
    if (err == ESP_OK) err = i2s_channel_enable(tx);
    if (err != ESP_OK) {
        (void)stop_tx(&tx, false);
        return err;
    }
    enabled = true;

    int32_t words[DOG_AUDIO_CHUNK];
    for (size_t pos = 0; pos < dog_audio_prompt_samples() && err == ESP_OK;) {
        const size_t count = dog_audio_prompt_samples() - pos > DOG_AUDIO_CHUNK
                                ? DOG_AUDIO_CHUNK
                                : dog_audio_prompt_samples() - pos;
        for (size_t i = 0; i < count; ++i) words[i] = wake_prompt[pos + i];
        size_t sent = 0;
        err = i2s_channel_write(tx, words, count * sizeof(words[0]), &sent, 1000);
        if (err == ESP_OK && sent != count * sizeof(words[0])) err = ESP_ERR_INVALID_SIZE;
        pos += sent / sizeof(words[0]);
    }
    const esp_err_t cleanup = stop_tx(&tx, enabled);
    if (err == ESP_OK) err = cleanup;
    if (err != ESP_OK) ESP_LOGW(TAG, "wake prompt playback failed: %s", esp_err_to_name(err));
    return err;
}
