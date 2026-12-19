#include "dog_audio.h"

#include <stdint.h>
#include <stdbool.h>
#include "driver/i2s_std.h"
#include "esp_log.h"
#ifdef DOG_AUDIO_PROBE
#include "driver/gpio.h"
#endif

#define DOG_AUDIO_PORT I2S_NUM_1
#define DOG_AUDIO_BCLK GPIO_NUM_41
#define DOG_AUDIO_WS GPIO_NUM_1
#define DOG_AUDIO_DOUT GPIO_NUM_38
#define DOG_AUDIO_RATE 16000
#define DOG_AUDIO_CHUNK 256
#define DOG_DMA_COUNT 4
#define DOG_STARTUP_BLOCKS 8 /* 128 ms of clocks before the first word */
#define DOG_GAIN_DIVISOR 4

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

/* Each frame is two signed 16-bit samples. Deliver the same word to either
 * channel selection on the amplifier. Never use the motor pins for a test. */
typedef struct { int16_t left, right; } dog_frame_t;
_Static_assert(sizeof(dog_frame_t) == 4, "Unexpected I2S frame padding");

static esp_err_t write_frames(i2s_chan_handle_t tx, const dog_frame_t *frames, size_t count)
{
    const size_t bytes = count * sizeof(*frames);
    size_t sent = 0;
    const esp_err_t err = i2s_channel_write(tx, frames, bytes, &sent, 160);
    if (err != ESP_OK) return err;
    return sent == bytes ? ESP_OK : ESP_ERR_INVALID_SIZE;
}

#ifdef DOG_AUDIO_PROBE
/* Sample the pads without changing their output routing. Nonzero counts
 * establish local activity, not clock frequency or reception at the amp. */
static const gpio_num_t pins[] = { DOG_AUDIO_BCLK, DOG_AUDIO_WS, DOG_AUDIO_DOUT };
static void sample_pads(unsigned changes[3])
{
    for (unsigned j = 0; j < 3; ++j) {
        int last = gpio_get_level(pins[j]);
        for (unsigned k = 0; k < 2048; ++k) {
            const int level = gpio_get_level(pins[j]);
            changes[j] += level != last;
            last = level;
        }
    }
}
#endif

esp_err_t dog_audio_play_wake(void)
{
    i2s_chan_handle_t tx = NULL;
    bool enabled = false;
    ESP_LOGI(TAG, "wake cue start: samples=%u I2S1 BCLK=41 WS=1 DOUT=38 stereo16",
             (unsigned)dog_audio_prompt_samples());
    i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(DOG_AUDIO_PORT, I2S_ROLE_MASTER);
    channel.dma_desc_num = DOG_DMA_COUNT;
    channel.dma_frame_num = DOG_AUDIO_CHUNK;
    channel.auto_clear_after_cb = true;
    esp_err_t err = i2s_new_channel(&channel, &tx, NULL);
    if (err != ESP_OK) return err;

    i2s_std_config_t config = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(DOG_AUDIO_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,
                                                         I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = DOG_AUDIO_BCLK,
            .ws = DOG_AUDIO_WS,
            .dout = DOG_AUDIO_DOUT,
            .din = I2S_GPIO_UNUSED,
        },
    };
    config.slot_cfg.slot_mask = I2S_STD_SLOT_BOTH;
    err = i2s_channel_init_std_mode(tx, &config);
    if (err == ESP_OK) err = i2s_channel_enable(tx);
    if (err != ESP_OK) {
        (void)stop_tx(&tx, false);
        return err;
    }
    enabled = true;

#ifdef DOG_AUDIO_PROBE
    unsigned changes[3] = {0};
    unsigned enabled_inputs = 0;
    while (enabled_inputs < 3 && gpio_input_enable(pins[enabled_inputs]) == ESP_OK) ++enabled_inputs;
#endif
    static const dog_frame_t silence[DOG_AUDIO_CHUNK];
    for (unsigned i = 0; i < DOG_STARTUP_BLOCKS && err == ESP_OK; ++i)
        err = write_frames(tx, silence, DOG_AUDIO_CHUNK);

    dog_frame_t frames[DOG_AUDIO_CHUNK];
    for (size_t pos = 0; pos < dog_audio_prompt_samples() && err == ESP_OK;) {
        const size_t left = dog_audio_prompt_samples() - pos;
        const size_t count = left > DOG_AUDIO_CHUNK ? DOG_AUDIO_CHUNK : left;
        for (size_t i = 0; i < count; ++i) {
            const int16_t sample = wake_prompt[pos + i] / DOG_GAIN_DIVISOR;
            frames[i] = (dog_frame_t){sample, sample};
        }
        err = write_frames(tx, frames, count);
#ifdef DOG_AUDIO_PROBE
        if (enabled_inputs == 3 && pos >= DOG_DMA_COUNT * DOG_AUDIO_CHUNK) sample_pads(changes);
#endif
        pos += count;
    }
    /* Successful writes only queue frames. Push the whole tail through DMA. */
    for (unsigned i = 0; i < DOG_DMA_COUNT + 2 && err == ESP_OK; ++i)
        err = write_frames(tx, silence, DOG_AUDIO_CHUNK);
#ifdef DOG_AUDIO_PROBE
    if (enabled_inputs == 3) {
        ESP_LOGI(TAG, "pad transitions: BCLK41=%u WS1=%u DOUT38=%u", changes[0], changes[1], changes[2]);
    } else {
        ESP_LOGW(TAG, "pad readback unavailable");
    }
    /* Leave the input buffers passive; I2S owns the output routing until teardown. */
#endif
    const esp_err_t cleanup = stop_tx(&tx, enabled);
    if (err == ESP_OK) err = cleanup;
    if (err != ESP_OK) ESP_LOGW(TAG, "wake prompt playback failed: %s", esp_err_to_name(err));
    else ESP_LOGI(TAG, "wake cue done: %u PCM samples sent, gain=25%%, DMA drained", (unsigned)dog_audio_prompt_samples());
    return err;
}
