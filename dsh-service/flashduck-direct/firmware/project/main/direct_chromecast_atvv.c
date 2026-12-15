#include "direct_chromecast_atvv.h"
#include "direct_asr_wire.h"

/* Wire layout and framing match the native dsh-g9n9n ATVV v1 reader. */
enum {
    OP_STOP = 0x00, OP_START = 0x04, OP_SEARCH = 0x08,
    OP_SYNC = 0x0a, OP_CAPS = 0x0b, OP_REFUSED = 0x0c,
    PCM_OFFSET = 44, IMA_MAX_INDEX = 88,
};

const uint8_t direct_chromecast_atvv_get_caps[DIRECT_CHROMECAST_ATVV_GET_CAPS_SIZE] = {
    0x0a, 0x01, 0x00, 0x00, 0x03, 0x03,
};

static uint16_t read_be16(const uint8_t *data)
{
    return (uint16_t)(((uint16_t)data[0] << 8) | data[1]);
}

direct_chromecast_atvv_event_t direct_chromecast_atvv_parse(const uint8_t *data, size_t len)
{
    direct_chromecast_atvv_event_t event = {0};
    if (!data || !len) return event;
    event.opcode = data[0];
    switch (event.opcode) {
    case OP_STOP:
        event.kind = DIRECT_CHROMECAST_ATVV_STOP;
        event.has_stop_reason = len >= 2;
        if (event.has_stop_reason) event.stop_reason = data[1];
        break;
    case OP_START:
        if (len < 4) goto malformed;
        event.kind = DIRECT_CHROMECAST_ATVV_START;
        event.trigger = data[1];
        event.codec = data[2];
        event.sid = data[3];
        break;
    case OP_SEARCH:
        event.kind = DIRECT_CHROMECAST_ATVV_SEARCH;
        break;
    case OP_SYNC: {
        if (len < 7) goto malformed;
        event.kind = DIRECT_CHROMECAST_ATVV_SYNC;
        const int32_t predictor = read_be16(data + 4);
        event.predictor = (int16_t)(predictor > INT16_MAX ? predictor - 65536 : predictor);
        event.index = data[6];
        break;
    }
    case OP_CAPS: {
        if (len < 7) goto malformed;
        event.kind = DIRECT_CHROMECAST_ATVV_CAPS;
        event.version = read_be16(data + 1);
        /* Compatibility CAPS layout and zero-frame default used by the native
         * reader. A parsed version still needs to pass the caller's v1 gate. */
        const bool legacy = data[3] == 0 && len >= 9 && (data[4] & 3u) != 0;
        event.codecs = legacy ? data[4] : data[3];
        event.interaction = legacy ? 3u : data[4];
        event.frame_bytes = read_be16(data + 5);
        if (!event.frame_bytes) event.frame_bytes = 120;
        break;
    }
    case OP_REFUSED:
        event.kind = DIRECT_CHROMECAST_ATVV_REFUSED;
        break;
    default:
        break;
    }
    return event;

malformed:
    event.kind = DIRECT_CHROMECAST_ATVV_MALFORMED;
    return event;
}

static const int16_t ima_step[IMA_MAX_INDEX + 1] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31,
    34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143,
    157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544,
    598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707,
    1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871,
    5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899,
    15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767,
};
static const int8_t ima_index_delta[] = {-1, -1, -1, -1, 2, 4, 6, 8};

static void decode_nibble(direct_chromecast_atvv_audio_t *audio, uint8_t nibble)
{
    const int32_t step = ima_step[audio->index];
    int32_t delta = step >> 3;
    if (nibble & 4u) delta += step;
    if (nibble & 2u) delta += step >> 1;
    if (nibble & 1u) delta += step >> 2;
    const int32_t sample = audio->predictor + (nibble & 8u ? -delta : delta);
    audio->predictor = sample > INT16_MAX ? INT16_MAX : sample < INT16_MIN ? INT16_MIN : sample;
    const int index = audio->index + ima_index_delta[nibble & 7u];
    audio->index = (uint8_t)(index > IMA_MAX_INDEX ? IMA_MAX_INDEX : index < 0 ? 0 : index);
    duck_asr_u16(audio->wav + PCM_OFFSET + 2u * audio->samples++, (uint16_t)audio->predictor);
}

static void decode_pending(direct_chromecast_atvv_audio_t *audio)
{
    if (audio->sync_pending && !audio->finish_frame_before_sync) {
        audio->predictor = audio->sync_predictor;
        audio->index = audio->sync_index;
        audio->sync_pending = false;
    }
    audio->finish_frame_before_sync = false;
    const size_t slots = (DUCK_ASR_SAMPLES - audio->samples) / 2u;
    const size_t bytes = audio->pending_bytes < slots ? audio->pending_bytes : slots;
    for (size_t i = 0; i < bytes; ++i) {
        const uint8_t byte = audio->pending[i];
        decode_nibble(audio, byte >> 4);
        decode_nibble(audio, byte & 0x0fu);
    }
    audio->pending_bytes = 0;
}

bool direct_chromecast_atvv_begin(direct_chromecast_atvv_audio_t *audio,
                                  uint8_t *wav, size_t wav_size, size_t frame_bytes)
{
    if (!audio || !wav || wav_size < DUCK_ASR_WAV_SIZE ||
        !frame_bytes || frame_bytes > DIRECT_CHROMECAST_ATVV_MAX_FRAME_BYTES) return false;
    memset(audio, 0, sizeof(*audio));
    audio->wav = wav;
    audio->frame_bytes = frame_bytes;
    duck_asr_wav_header(wav);
    return true;
}

void direct_chromecast_atvv_sync(direct_chromecast_atvv_audio_t *audio,
                                 int16_t predictor, uint8_t index)
{
    if (!audio || !audio->wav) return;
    audio->sync_predictor = predictor;
    audio->sync_index = index > IMA_MAX_INDEX ? IMA_MAX_INDEX : index;
    audio->sync_pending = true;
    audio->finish_frame_before_sync = audio->pending_bytes != 0;
}

size_t direct_chromecast_atvv_feed(direct_chromecast_atvv_audio_t *audio,
                                  const uint8_t *data, size_t len)
{
    if (!audio || !audio->wav || !data) return direct_chromecast_atvv_samples(audio);
    while (len && audio->samples < DUCK_ASR_SAMPLES) {
        const size_t space = audio->frame_bytes - audio->pending_bytes;
        const size_t bytes = space < len ? space : len;
        memcpy(audio->pending + audio->pending_bytes, data, bytes);
        audio->pending_bytes += bytes;
        data += bytes;
        len -= bytes;
        if (audio->pending_bytes == audio->frame_bytes) decode_pending(audio);
    }
    return audio->samples;
}

size_t direct_chromecast_atvv_samples(const direct_chromecast_atvv_audio_t *audio)
{
    return audio ? audio->samples : 0;
}

size_t direct_chromecast_atvv_finish(direct_chromecast_atvv_audio_t *audio)
{
    if (!audio || !audio->wav) return direct_chromecast_atvv_samples(audio);
    if (audio->pending_bytes) decode_pending(audio);
    const size_t samples = audio->samples;
    memset(audio->wav + PCM_OFFSET + 2u * samples, 0, 2u * (DUCK_ASR_SAMPLES - samples));
    memset(audio, 0, sizeof(*audio));
    audio->samples = samples;
    return samples;
}
