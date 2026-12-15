#include "direct_opus.h"

#include <string.h>

#include "esp_opus_enc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"

_Static_assert(DUCK_OPUS_FRAME_SAMPLES == 960u, "60 ms at 16 kHz must be 960 samples");
_Static_assert(DUCK_OPUS_RATE == 16000u, "the capture path is 16 kHz mono");

/* The Espressif wrapper requires its recommended scratch capacity, even for
 * one CBR packet. Its output size includes 100 bytes above the nominal CBR
 * payload; only the actual encoded bytes count toward the wire limit. */
#define DUCK_OPUS_ENCODER_CAP (DUCK_OPUS_BITRATE * DUCK_OPUS_FRAME_MS / 8000u + 100u)

bool duck_opus_open(duck_opus_t *opus)
{
    if (!opus) return false;
    opus->encoder = NULL;
    const esp_opus_enc_config_t cfg = {
        .sample_rate = ESP_AUDIO_SAMPLE_RATE_16K,
        .channel = ESP_AUDIO_MONO,
        .bits_per_sample = ESP_AUDIO_BIT16,
        .bitrate = DUCK_OPUS_BITRATE,
        .frame_duration = ESP_OPUS_ENC_FRAME_DURATION_60_MS,
        .application_mode = ESP_OPUS_ENC_APPLICATION_VOIP,
        .complexity = 0,
        .enable_fec = false,
        .enable_dtx = false,
        .enable_vbr = false,
    };
    void *handle = NULL;
    if (esp_opus_enc_open((void *)&cfg, sizeof(cfg), &handle) != ESP_AUDIO_ERR_OK || !handle) {
        ESP_LOGW("duck.opus", "Opus encoder unavailable");
        return false;
    }
    int in_size = 0, out_size = 0;
    const esp_audio_err_t status = esp_opus_enc_get_frame_size(handle, &in_size, &out_size);
    if (status != ESP_AUDIO_ERR_OK || in_size != (int)(DUCK_OPUS_FRAME_SAMPLES * sizeof(int16_t)) ||
        out_size <= 0 || out_size > (int)DUCK_OPUS_ENCODER_CAP) {
        ESP_LOGW("duck.opus", "Opus frame geometry rejected: status=%d in=%d scratch=%d",
                 (int)status, in_size, out_size);
        esp_opus_enc_close(handle);
        return false;
    }
    opus->encoder = handle;
    return true;
}

void duck_opus_close(duck_opus_t *opus)
{
    if (opus && opus->encoder) {
        esp_opus_enc_close(opus->encoder);
        opus->encoder = NULL;
    }
}

size_t duck_opus_encode(duck_opus_t *opus, const int16_t *pcm, size_t samples,
                        uint8_t *out, size_t cap)
{
    if (!opus || !opus->encoder || !pcm || !out || !samples || samples > DUCK_OPUS_MAX_SAMPLES) return 0;
    int16_t tail[DUCK_OPUS_FRAME_SAMPLES];
    uint8_t packet[DUCK_OPUS_ENCODER_CAP];
    memset(tail, 0, sizeof(tail));
    size_t written = 0;
    for (size_t offset = 0; offset < samples; offset += DUCK_OPUS_FRAME_SAMPLES) {
        const size_t count = samples - offset < DUCK_OPUS_FRAME_SAMPLES
                                 ? samples - offset
                                 : DUCK_OPUS_FRAME_SAMPLES;
        const int16_t *frame = pcm + offset;
        if (count < DUCK_OPUS_FRAME_SAMPLES) {
            memcpy(tail, frame, count * sizeof(int16_t));
            frame = tail;
        }
        esp_audio_enc_in_frame_t in = {
            .buffer = (uint8_t *)frame,
            .len = sizeof(tail),
        };
        esp_audio_enc_out_frame_t encoded = {
            .buffer = packet,
            .len = sizeof(packet),
        };
        if (esp_opus_enc_process(opus->encoder, &in, &encoded) != ESP_AUDIO_ERR_OK ||
            encoded.encoded_bytes == 0 || encoded.encoded_bytes > DUCK_OPUS_PACKET_MAX ||
            written + 2u + encoded.encoded_bytes > cap) {
            memset(packet, 0, sizeof(packet));
            return 0;
        }
        out[written] = (uint8_t)(encoded.encoded_bytes >> 8);
        out[written + 1] = (uint8_t)encoded.encoded_bytes;
        memcpy(out + written + 2, packet, encoded.encoded_bytes);
        written += 2u + encoded.encoded_bytes;
    }
    memset(packet, 0, sizeof(packet));
    memset(tail, 0, sizeof(tail));
    return written;
}

/* The pinned ESP32-S3 SILK library needs a 9520-byte fixed frame plus
 * nested and variable allocations. Put only this CPU-only codec in PSRAM;
 * do not call TLS, NVS, flash or device I/O from this task. */
#define OPUS_TASK_STACK_BYTES (40u * 1024u)

typedef struct {
    const int16_t *pcm;
    size_t samples;
    uint8_t *out;
    size_t cap;
    size_t written;
    unsigned min_stack;
    SemaphoreHandle_t done;
} opus_job_t;

static void encode_worker(void *arg)
{
    opus_job_t *job = arg;
    duck_opus_t encoder;
    if (duck_opus_open(&encoder)) {
        job->written = duck_opus_encode(&encoder, job->pcm, job->samples, job->out, job->cap);
        duck_opus_close(&encoder);
    }
    job->min_stack = (unsigned)uxTaskGetStackHighWaterMark(NULL);
    /* Caller owns the job, input and output and joins this task after giving
     * the semaphore. Nothing below this point may touch the job again. */
    xSemaphoreGive(job->done);
    for (;;) vTaskSuspend(NULL);
}

size_t duck_opus_encode_turn(const int16_t *pcm, size_t samples, uint8_t *out, size_t cap)
{
    if (!pcm || !samples || samples > DUCK_OPUS_MAX_SAMPLES || !out || !cap) return 0;
    StaticSemaphore_t sem_storage;
    opus_job_t job = {
        .pcm = pcm, .samples = samples, .out = out, .cap = cap,
        .done = xSemaphoreCreateBinaryStatic(&sem_storage),
    };
    if (!job.done) return 0;
    TaskHandle_t task = NULL;
    if (xTaskCreateWithCaps(encode_worker, "duck_opus", OPUS_TASK_STACK_BYTES, &job,
                            uxTaskPriorityGet(NULL), &task, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        vSemaphoreDelete(job.done);
        ESP_LOGW("duck.opus", "Cannot create Opus worker (PSRAM stack %u bytes)", OPUS_TASK_STACK_BYTES);
        return 0;
    }
    /* Never return while the codec still owns the turn buffers, even if the
     * network deadline or cancellation fires. The caller checks it before TLS. */
    while (xSemaphoreTake(job.done, portMAX_DELAY) != pdTRUE) {}
    vTaskDeleteWithCaps(task);
    vSemaphoreDelete(job.done);
    ESP_LOGI("duck.opus", "Encode done: %u bytes, minimum free PSRAM stack %u bytes",
             (unsigned)job.written, job.min_stack);
    return job.written;
}
