#include "direct_voice_sse.h"
#include "direct_tts.h"
#include "direct_tts_stream.h"
#include "duck_json.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

static bool metadata(direct_voice_sse_t *s, char *data)
{
    cJSON *root = duck_port_parse_json(data);
    const cJSON *response = cJSON_GetObjectItemCaseSensitive(root, "response");
    const char *text = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(root, "transcript"));
    const char *token = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(root, "continuation"));
    bool ok = cJSON_IsObject(root) && cJSON_GetArraySize(root) == 3 && cJSON_IsObject(response) &&
              text && strlen(text) <= DUCK_VOICE_TRANSCRIPT_MAX && (!!*text == s->initial) &&
              token && (!*token || duck_voice_token_valid(token));
    char *model = ok ? cJSON_PrintUnformatted(response) : NULL;
    if (model) {
        memcpy(s->step->transcript, text, strlen(text) + 1);
        memcpy(s->step->continuation, token, strlen(token) + 1);
    }
    cJSON_Delete(root);
    if (!model) return false;
    const size_t n = strlen(model);
    ok = n <= DUCK_VOICE_JSON_MAX && s->check(s->context, model, s->step);
    duck_voice_wipe(model, n);
    cJSON_free(model);
    return ok;
}

/* Replay is optional. Keep the previous clip until this response commits;
 * never retain a prefix if a larger contiguous PSRAM block is unavailable. */
static void cache_pcm(direct_voice_sse_t *s, const uint8_t *pcm, size_t bytes)
{
    if (s->no_cache) return;
    duck_voice_clip_t *clip = &s->step->clip;
    if (clip->bytes + bytes > s->capacity) {
        size_t cap = s->capacity ? s->capacity * 2 : 16384u;
        if (cap > DUCK_SSE_PCM_MAX) cap = DUCK_SSE_PCM_MAX;
        uint8_t *next = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!next) {
            duck_voice_clip_clear(clip);
            s->no_cache = true;
            ESP_LOGW("duck.voice", "%s", "Replay cache unavailable; continuing live playback");
            return;
        }
        const size_t used = clip->bytes;
        if (used) memcpy(next, clip->data, used);
        duck_voice_clip_clear(clip);
        *clip = (duck_voice_clip_t){.data = next, .bytes = used};
        s->capacity = cap;
    }
    memcpy(clip->data + clip->bytes, pcm, bytes);
    clip->bytes += bytes;
}

static bool dispatch(direct_voice_sse_t *s)
{
    char *event = s->event;
    if (strncmp(event, "event: ", 7)) return false;
    char *line = strchr(event, '\n');
    if (!line || strncmp(line, "\ndata: ", 7)) return false;
    *line = '\0';
    char *data = line + 7;
    event += 7;
    if (strchr(data, '\n')) return false;
    if (!s->active(s->deadline)) {
        s->active_failed = true;
        return false;
    }
    if (!s->meta) {
        s->meta = !strcmp(event, "meta") && metadata(s, data);
        return s->meta;
    }
    if (!strcmp(event, "done")) {
        s->done = !strcmp(data, "{}") && (s->step->continuation[0] || s->total_pcm);
        return s->done;
    }
    if (!strcmp(event, "error")) {
        ESP_LOGW("duck.voice", "%s", "SSE server reported error; not retried");
        return false;
    }
    if (strcmp(event, "audio") || s->step->continuation[0]) return false;
    size_t n;
    if (duck_tts_pcm_decode_in_place(data, 3072, &n) != ESP_OK || n > DUCK_SSE_PCM_MAX - s->total_pcm) return false;
    s->started = true;
    const esp_err_t err = direct_tts_stream_push((const uint8_t *)data, n, s->deadline, s->active);
    if (err != ESP_OK) {
        s->push_error = err;
        ESP_LOGW("duck.voice", "SSE push failed err=%d pcm=%u", (int)err, (unsigned)s->total_pcm);
        return false;
    }
    s->total_pcm += n;
    cache_pcm(s, (const uint8_t *)data, n);
    return true;
}

bool direct_voice_sse_feed(direct_voice_sse_t *s, const uint8_t *data, size_t bytes)
{
    for (size_t i = 0; i < bytes; ++i) {
        const uint8_t ch = data[i];
        if (s->done || !ch || (s->cr && ch != '\n')) return false;
        s->cr = ch == '\r';
        if (s->cr) continue;
        if (ch == '\n' && s->used && s->event[s->used - 1] == '\n') {
            s->event[s->used - 1] = '\0';
            if (!dispatch(s)) return false;
            s->used = 0;
        } else {
            if (s->used == DUCK_SSE_EVENT_MAX) return false;
            s->event[s->used++] = (char)ch;
        }
    }
    return true;
}

bool direct_voice_sse_end(direct_voice_sse_t *s, bool http_complete)
{
    const bool active = s->active(s->deadline);
    bool ok = http_complete && s->done && !s->cr && !s->used && active;
    if (!active) s->active_failed = true;
    ESP_LOGW("duck.voice", "SSE end diag http_complete=%d meta=%d done=%d active=%d active_failed=%d pcm=%u push_err=%d",
             http_complete, s->meta, s->done, active, s->active_failed,
             (unsigned)s->total_pcm, (int)s->push_error);
    if (s->started) {
        bool stopped = false;
        if (direct_tts_stream_end(ok, &stopped) != ESP_OK) ok = false;
        if (ok) s->step->playout = stopped ? DUCK_STREAM_STOPPED : DUCK_STREAM_PLAYED;
    }
    return ok;
}
