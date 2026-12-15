#include "direct_barge_audio.h"

#include <stdalign.h>
#include <stdatomic.h>
#include <string.h>
#include "driver/i2s_std.h"
#include "esp_aec.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_vad.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"

#if !CONFIG_IDF_TARGET_ESP32S3
#error "FlashDuck CAM synchronized duplex requires ESP32-S3"
#endif

/* Descriptors use 32-bit Philips left-slot samples, exactly like the existing
 * simplex speaker and mic. AEC works in its own exact, queried frame size. */
enum {
    RATE = 16000,
    MAX_AEC_FRAME = 512,
    TX_DESC = 4,
    ISR_QUEUE_DEPTH = 4,
    VAD_FRAME_MS = 20,
    VAD_SAMPLES = RATE * VAD_FRAME_MS / 1000,
    IO_WAIT_MS = 45,
    READ_LIMIT_US = 90000,
    /* Let the echo canceller converge, and tolerate short intra-word gaps. */
    AEC_WARMUP_US = 120000,
    PLAYBACK_GAP_US = 40000,
    /* Lower than the quietest normal speech volume, but exclude dither. */
    REF_AUDIBLE_PEAK = 6,
};

typedef struct {
    int64_t at;
    bool audible;
    alignas(16) int16_t pcm[MAX_AEC_FRAME];
} dma_frame_t;

typedef struct {
    QueueHandle_t queue;
    dma_frame_t irq_frame; /* Written by that channel's ISR only. */
    atomic_bool lost;
} dma_inbox_t;

static struct {
    i2s_chan_handle_t rx, tx;
    bool rx_enabled, tx_enabled;
    atomic_bool cut; /* Cross-task cancellation; handle lifetime is caller-owned. */
    atomic_bool drained; /* Last hardware playback finished, irrespective of cached AEC frames. */
    aec_handle_t *aec;
    vad_handle_t vad;
    size_t frame_n;
    dma_inbox_t mic, ref;
    dma_frame_t rx_frame, tx_frame;
    alignas(16) int16_t cleaned[MAX_AEC_FRAME];
    size_t cleaned_off;
    bool cleaned_audible;
    int64_t first_audio, last_audio, cut_at;
    int16_t output[VAD_SAMPLES]; /* Reused by voice task; returned by read. */
    int32_t pending[MAX_AEC_FRAME]; /* TTS owner only after start. */
    size_t pending_n;
    bool sent;
} audio;

/* Extract signed PCM without relying on signed right shift.
 * The TX reference is the top 16 bits of the actual post-volume slot. */
static inline int32_t IRAM_ATTR floor_div_pow2(int32_t v, unsigned shift)
{
    return v >= 0 ? (int32_t)((uint32_t)v >> shift) : -1 - (int32_t)((uint32_t)(-1 - v) >> shift);
}

static bool IRAM_ATTR dma_frame(dma_inbox_t *in, i2s_event_data_t *event, bool ref)
{
    if (!event->dma_buf || event->size != audio.frame_n * sizeof(int32_t)) {
        atomic_store_explicit(&in->lost, true, memory_order_relaxed);
        return false;
    }
    const int32_t *raw = event->dma_buf;
    dma_frame_t *frame = &in->irq_frame;
    frame->at = esp_timer_get_time();
    frame->audible = false;
    for (size_t i = 0; i < audio.frame_n; ++i) {
        int32_t sample = floor_div_pow2(raw[i], ref ? 16u : 12u);
        if (!ref) sample = sample > INT16_MAX ? INT16_MAX : sample < -INT16_MAX ? -INT16_MAX : sample;
        frame->pcm[i] = (int16_t)sample;
        if (ref && (sample >= REF_AUDIBLE_PEAK || sample <= -REF_AUDIBLE_PEAK)) frame->audible = true;
    }
    BaseType_t wake = pdFALSE;
    if (xQueueSendFromISR(in->queue, frame, &wake) != pdTRUE) {
        atomic_store_explicit(&in->lost, true, memory_order_relaxed);
    }
    return wake == pdTRUE;
}

static bool IRAM_ATTR on_rx(i2s_chan_handle_t ch, i2s_event_data_t *event, void *ctx)
{
    (void)ch;
    return dma_frame(ctx, event, false);
}

static bool IRAM_ATTR on_tx(i2s_chan_handle_t ch, i2s_event_data_t *event, void *ctx)
{
    (void)ch;
    /* IDF calls on_sent before auto_clear_after_cb and before returning the
     * buffer to the writer. This is the DMA stream, not unclocked HTTP PCM. */
    return dma_frame(ctx, event, true);
}

static esp_err_t stop_channel(i2s_chan_handle_t *handle, bool *enabled)
{
    if (!*handle) return ESP_OK;
    if (*enabled) {
        const esp_err_t e = i2s_channel_disable(*handle);
        if (e != ESP_OK) return e;
        *enabled = false;
    }
    const esp_err_t e = i2s_del_channel(*handle);
    if (e == ESP_OK) *handle = NULL;
    return e;
}

esp_err_t direct_barge_audio_stop(void)
{
    atomic_store(&audio.cut, true);
    const esp_err_t tx = stop_channel(&audio.tx, &audio.tx_enabled);
    const esp_err_t rx = stop_channel(&audio.rx, &audio.rx_enabled);
    /* Keep failed handles and ISR storage alive; the caller may retry. */
    if (tx != ESP_OK || rx != ESP_OK) return tx != ESP_OK ? tx : rx;
    if (audio.vad) vad_destroy(audio.vad);
    if (audio.aec) aec_destroy(audio.aec);
    if (audio.mic.queue) vQueueDeleteWithCaps(audio.mic.queue);
    if (audio.ref.queue) vQueueDeleteWithCaps(audio.ref.queue);
    audio.aec = NULL;
    audio.vad = NULL;
    audio.mic.queue = audio.ref.queue = NULL;
    return ESP_OK;
}

esp_err_t direct_barge_audio_start(void)
{
    if (audio.tx || audio.rx || audio.aec || audio.vad) return ESP_ERR_INVALID_STATE;
    esp_err_t e = ESP_ERR_NO_MEM;
    audio.aec = aec_create(RATE, 4, 1, AEC_MODE_FD_LOW_COST);
    if (!audio.aec) goto fail;
    const int frame_n = aec_get_chunksize(audio.aec);
    if (frame_n < 128 || frame_n > MAX_AEC_FRAME || (frame_n & 1) != 0) {
        e = ESP_ERR_NOT_SUPPORTED;
        goto fail;
    }
    audio.frame_n = (size_t)frame_n;
    audio.vad = vad_create(VAD_MODE_3);
    if (!audio.vad) goto fail;
    const size_t item_bytes = offsetof(dma_frame_t, pcm) + audio.frame_n * sizeof(int16_t);
    const uint32_t queue_caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    audio.mic.queue = xQueueCreateWithCaps(ISR_QUEUE_DEPTH, item_bytes, queue_caps);
    audio.ref.queue = xQueueCreateWithCaps(ISR_QUEUE_DEPTH, item_bytes, queue_caps);
    if (!audio.mic.queue || !audio.ref.queue) goto fail;

    atomic_store(&audio.mic.lost, false);
    atomic_store(&audio.ref.lost, false);
    atomic_store(&audio.cut, false);
    atomic_store(&audio.drained, false);
    audio.first_audio = audio.last_audio = audio.cut_at = 0;
    audio.cleaned_off = audio.frame_n;
    audio.pending_n = 0;
    audio.sent = false;

    i2s_chan_config_t ch = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    ch.dma_desc_num = TX_DESC;
    ch.dma_frame_num = (uint32_t)frame_n;
    ch.auto_clear_after_cb = true;
    e = i2s_new_channel(&ch, &audio.tx, &audio.rx);
    if (e != ESP_OK) goto fail;
    i2s_std_config_t std = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {.mclk = I2S_GPIO_UNUSED, .bclk = GPIO_NUM_42, .ws = GPIO_NUM_40,
                     .dout = GPIO_NUM_39, .din = GPIO_NUM_41},
    };
    std.slot_cfg.slot_bit_width = I2S_SLOT_BIT_WIDTH_32BIT;
    std.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;
    /* Same std config on both sides. IDF6 makes the second one the slave on
     * the shared BCLK/WS. Keep RX master so mic stays live when we cut TX. */
    e = i2s_channel_init_std_mode(audio.rx, &std);
    if (e == ESP_OK) e = i2s_channel_init_std_mode(audio.tx, &std);
    if (e != ESP_OK) goto fail;
    i2s_chan_info_t info;
    e = i2s_channel_get_info(audio.tx, &info);
    if (e != ESP_OK) goto fail;
    if (info.pair_chan != audio.rx || info.role != I2S_ROLE_SLAVE) {
        e = ESP_ERR_INVALID_STATE;
        goto fail;
    }
    const i2s_event_callbacks_t rx_cbs = {.on_recv = on_rx}, tx_cbs = {.on_sent = on_tx};
    e = i2s_channel_register_event_callback(audio.rx, &rx_cbs, &audio.mic);
    if (e == ESP_OK) e = i2s_channel_register_event_callback(audio.tx, &tx_cbs, &audio.ref);
    if (e != ESP_OK) goto fail;
    /* Start the clock follower before the master so their first DMA blocks
     * are driven by the same sample clocks from the beginning. */
    e = i2s_channel_enable(audio.tx);
    if (e != ESP_OK) goto fail;
    audio.tx_enabled = true;
    e = i2s_channel_enable(audio.rx);
    if (e != ESP_OK) goto fail;
    audio.rx_enabled = true;
    return ESP_OK;
fail: {
        const esp_err_t cleanup = direct_barge_audio_stop();
        return cleanup == ESP_OK ? e : cleanup;
    }
}

esp_err_t direct_barge_audio_cut(void)
{
    atomic_store(&audio.cut, true);
    if (!audio.tx_enabled) return ESP_OK;
    /* IDF ends a current write and takes the channel semaphore before
     * stopping it; our one-descriptor writes have a bounded timeout. */
    const esp_err_t e = i2s_channel_disable(audio.tx);
    if (e == ESP_OK) {
        audio.tx_enabled = false;
        audio.cut_at = esp_timer_get_time();
    }
    return e;
}

static esp_err_t send_pending(void)
{
    if (atomic_load(&audio.cut)) return ESP_ERR_INVALID_STATE;
    if (audio.pending_n != audio.frame_n) return ESP_ERR_INVALID_SIZE;
    size_t sent;
    const size_t bytes = audio.frame_n * sizeof(audio.pending[0]);
    const esp_err_t e = i2s_channel_write(audio.tx, audio.pending, bytes, &sent, IO_WAIT_MS);
    if (atomic_load(&audio.cut)) return ESP_ERR_INVALID_STATE;
    if (e != ESP_OK || sent != bytes) return e == ESP_OK ? ESP_FAIL : e;
    audio.pending_n = 0;
    audio.sent = true;
    return ESP_OK;
}

esp_err_t direct_barge_audio_write(const int16_t *pcm, size_t n, int32_t gain)
{
    if (!pcm || !n || gain < 0 || gain > 65536) return ESP_ERR_INVALID_ARG;
    if (!audio.tx || atomic_load(&audio.cut) || atomic_load(&audio.drained)) return ESP_ERR_INVALID_STATE;
    while (n) {
        const size_t left = audio.frame_n - audio.pending_n;
        const size_t take = n < left ? n : left;
        for (size_t i = 0; i < take; ++i) audio.pending[audio.pending_n++] = (int32_t)pcm[i] * gain;
        if (audio.pending_n == audio.frame_n) {
            const esp_err_t e = send_pending();
            if (e != ESP_OK) return e;
        }
        pcm += take;
        n -= take;
    }
    return atomic_load(&audio.cut) ? ESP_ERR_INVALID_STATE : ESP_OK;
}

unsigned direct_barge_audio_dma_us(void)
{
    return (unsigned)(TX_DESC * audio.frame_n * 1000000u / RATE);
}

esp_err_t direct_barge_audio_drain(void)
{
    if (!audio.tx || atomic_load(&audio.cut) || atomic_load(&audio.drained)) return ESP_ERR_INVALID_STATE;
    if (!audio.sent && !audio.pending_n) return ESP_ERR_INVALID_RESPONSE;
    if (audio.pending_n) {
        memset(audio.pending + audio.pending_n, 0, (audio.frame_n - audio.pending_n) * sizeof(audio.pending[0]));
        audio.pending_n = audio.frame_n;
        const esp_err_t e = send_pending();
        if (e != ESP_OK) return e;
    }
    /* Move beyond the last real frame in both the descriptor ring and FIFO. */
    memset(audio.pending, 0, audio.frame_n * sizeof(audio.pending[0]));
    for (unsigned i = 0; i <= TX_DESC; ++i) {
        audio.pending_n = audio.frame_n;
        const esp_err_t e = send_pending();
        if (e != ESP_OK) return e;
    }
    atomic_store(&audio.drained, true);
    return ESP_OK;
}

static bool receive(QueueHandle_t queue, dma_frame_t *dest, int64_t end)
{
    const int64_t left_us = end - esp_timer_get_time();
    return left_us > 0 && xQueueReceive(queue, dest, pdMS_TO_TICKS((uint32_t)((left_us + 999) / 1000)) + 1) == pdTRUE;
}

static esp_err_t next_clean_frame(int64_t end)
{
    if (!receive(audio.mic.queue, &audio.rx_frame, end)) return ESP_ERR_TIMEOUT;
    if (atomic_load_explicit(&audio.mic.lost, memory_order_relaxed)) return ESP_ERR_INVALID_RESPONSE;
    const bool cut = atomic_load(&audio.cut);
    const int64_t frame_us = (int64_t)audio.frame_n * 1000000 / RATE;
    if (cut) {
        if (audio.tx_enabled) return ESP_ERR_INVALID_STATE; /* Failed to mute. */
        if (audio.rx_frame.at <= audio.cut_at + frame_us) {
            /* One partially clocked buffer cannot yield a DMA EOF reference.
             * Mute uncertain PCM at the transition, not the preceding clean
             * pre-roll or subsequent samples of the user's interrupted turn. */
            memset(audio.cleaned, 0, audio.frame_n * sizeof(int16_t));
            audio.cleaned_audible = false;
            audio.cleaned_off = 0;
            return ESP_OK;
        }
        memset(audio.tx_frame.pcm, 0, audio.frame_n * sizeof(int16_t));
    } else {
        const bool got_ref = receive(audio.ref.queue, &audio.tx_frame, end);
        if (atomic_load_explicit(&audio.ref.lost, memory_order_relaxed)) return ESP_ERR_INVALID_RESPONSE;
        if (!got_ref) return ESP_ERR_TIMEOUT;
        /* TX DMA may finish ahead of its final wire bit by a short FIFO.
         * Keep frames in hardware clock order and reject mismatched blocks
         * (or a delay larger than a FIFO), never substitute raw mic playback. */
        const int64_t slack = frame_us * 3 / 4;
        const int64_t diff = audio.rx_frame.at - audio.tx_frame.at;
        if (diff < -slack || diff > slack) return ESP_ERR_INVALID_RESPONSE;
        if (audio.tx_frame.audible) {
            if (!audio.first_audio) audio.first_audio = audio.rx_frame.at;
            audio.last_audio = audio.rx_frame.at;
        }
    }
    aec_process(audio.aec, audio.rx_frame.pcm, audio.tx_frame.pcm, audio.cleaned);
    audio.cleaned_off = 0;
    audio.cleaned_audible = !cut && audio.first_audio &&
        audio.rx_frame.at - audio.first_audio >= AEC_WARMUP_US &&
        audio.rx_frame.at - audio.last_audio <= PLAYBACK_GAP_US;
    return ESP_OK;
}

esp_err_t direct_barge_audio_read(const int16_t **pcm, size_t *n, bool *vad, bool *audible)
{
    if (!pcm || !n || !vad || !audible) return ESP_ERR_INVALID_ARG;
    *pcm = NULL;
    *n = 0;
    *vad = *audible = false;
    if (!audio.rx_enabled || !audio.aec) return ESP_ERR_INVALID_STATE;
    const int64_t end = esp_timer_get_time() + READ_LIMIT_US;
    bool in_playback = true;
    for (size_t off = 0; off < VAD_SAMPLES;) {
        if (audio.cleaned_off == audio.frame_n) {
            const esp_err_t e = next_clean_frame(end);
            if (e != ESP_OK) return e;
        }
        const size_t left = audio.frame_n - audio.cleaned_off;
        const size_t take = VAD_SAMPLES - off < left ? VAD_SAMPLES - off : left;
        memcpy(audio.output + off, audio.cleaned + audio.cleaned_off, take * sizeof(int16_t));
        in_playback = in_playback && audio.cleaned_audible;
        audio.cleaned_off += take;
        off += take;
    }
    const bool cut = atomic_load(&audio.cut);
    *audible = !cut && !atomic_load(&audio.drained) && in_playback &&
        esp_timer_get_time() - audio.last_audio <= PLAYBACK_GAP_US;
    /* The capture gate counts consecutive speech frames itself. Do not feed
     * it the triggered VAD's 160 ms speech hold, which can promote a short
     * residual echo to a playback interruption after the echo has stopped.
     * The endpoint uses its own sample-counted quiet window as well. */
    if (*audible || cut) *vad = vad_process(audio.vad, audio.output, RATE, VAD_FRAME_MS) == VAD_SPEECH;
    *n = VAD_SAMPLES;
    *pcm = audio.output;
    return ESP_OK;
}
