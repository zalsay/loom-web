#include "direct_responses_voice.h"
#include "direct_app.h"
#include "direct_asr_wire.h"
#include "direct_dr01_wire.h"
#include "direct_voice_sse.h"
#include "direct_opus.h"
#include "duck_json.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_tls.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define IO_US INT64_C(8000000)
#define HEADER_US INT64_C(85000000)
#define CHUNK 2048u
#define HEAD_CAP 4096u
#ifdef FLASHDUCK_VOICE_DR01
#define BODY_CAP (DUCK_DR01_HEADER_BYTES + DUCK_DR01_MODEL_MAX + DUCK_DR01_TRANSCRIPT_MAX + \
                  DUCK_DR01_CONT_LEN + DUCK_DR01_PCM_MAX)
#else
#define BODY_CAP DUCK_SSE_BODY_MAX
#endif

extern const char _binary_isrg_roots_pem_start[] __asm__("_binary_isrg_roots_pem_start");
extern const char _binary_isrg_roots_pem_end[] __asm__("_binary_isrg_roots_pem_end");

typedef struct {
    esp_tls_t *tls;
    bool (*active)(int64_t);
    int64_t deadline;
} request_t;

typedef struct {
    size_t pos, used;
    bool chunked, close_delimited;
    uint8_t bytes[HEAD_CAP];
} reader_t;

/* The single voice transport worker owns this flag. No LCD calls on the audio path. */
static atomic_bool waiting_for_reply;

bool direct_voice_waiting_for_reply(void)
{
    return atomic_load(&waiting_for_reply);
}

static int64_t until(const request_t *r, int64_t window)
{
    const int64_t t = esp_timer_get_time() + window;
    return t < r->deadline ? t : r->deadline;
}

static void poll_wait(void) { vTaskDelay(pdMS_TO_TICKS(15) + 1); }

static bool connect_tls(const request_t *r)
{
    /* IDF 6.0.1 reuses the select() fd sets for the pending TCP connect;
     * a short select timeout clears them and later calls can't see readiness.
     * Give TCP time for a retransmit, within the overall TLS deadline. */
    const esp_tls_cfg_t cfg = {.non_block = true, .timeout_ms = 1800,
        .cacert_buf = (const unsigned char *)_binary_isrg_roots_pem_start,
        .cacert_bytes = (size_t)(_binary_isrg_roots_pem_end - _binary_isrg_roots_pem_start)};
    const int64_t deadline = until(r, IO_US);
    while (r->active(deadline)) {
        const int rc = esp_tls_conn_new_async(DUCK_RESPONSES_HOST, sizeof(DUCK_RESPONSES_HOST) - 1, 443, &cfg, r->tls);
        if (rc < 0) {
            ESP_LOGW("duck.responses.voice", "Voice TLS handshake failed");
            return false;
        }
        if (rc == 1) return r->active(deadline);
        poll_wait();
    }
    if (r->active(INT64_MAX)) ESP_LOGW("duck.responses.voice", "%s", "Voice TLS connection deadline expired");
    return false;
}

static bool want_io(ssize_t n)
{
    return n == ESP_TLS_ERR_SSL_WANT_READ || n == ESP_TLS_ERR_SSL_WANT_WRITE;
}

static bool write_exact(const request_t *r, const void *data, size_t n)
{
    const uint8_t *p = data;
    while (n) {
        const size_t chunk = n > CHUNK ? CHUNK : n;
        const int64_t deadline = until(r, IO_US);
        while (true) {
            if (!r->active(deadline)) return false;
            const ssize_t k = esp_tls_conn_write(r->tls, p, chunk);
            if (want_io(k)) { poll_wait(); continue; }
            if (k <= 0 || (size_t)k > chunk) return false;
            n -= (size_t)k; p += k; break;
        }
    }
    return true;
}

static ssize_t recv_tls(const request_t *r, void *out, size_t n, int64_t deadline)
{
    while (r->active(deadline)) {
        const ssize_t got = esp_tls_conn_read(r->tls, out, n);
        if (!want_io(got)) return got;
        poll_wait();
    }
    return -1;
}

/* Keep bytes received with the header for body and overrun validation. */
static bool read_headers(const request_t *r, reader_t *rd)
{
    const int64_t deadline = until(r, HEADER_US);
    size_t scan = 0;
    while (rd->used < sizeof(rd->bytes)) {
        const size_t room = sizeof(rd->bytes) - rd->used;
        const ssize_t got = recv_tls(r, rd->bytes + rd->used, room, deadline);
        if (got <= 0 || (size_t)got > room) return false;
        rd->used += (size_t)got;
        for (; scan + 4 <= rd->used; scan++) {
            if (!memcmp(rd->bytes + scan, "\r\n\r\n", 4)) { rd->pos = scan + 4; return true; }
        }
    }
    return false;
}

static bool decimal_length(const char *v, size_t *out)
{
    if (!*v) return false;
    size_t n = 0;
    for (; *v; v++) {
        if (*v < '0' || *v > '9' || n > (BODY_CAP - (unsigned)(*v - '0')) / 10u) return false;
        n = n * 10u + (unsigned)(*v - '0');
    }
    *out = n;
    return n != 0;
}

static bool header_name_byte(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           (c != 0 && strchr("!#$%&'*+-.^_`|~", c) != NULL);
}

/* Only one HTTP/1.x response on this TLS session. No interim responses,
 * compression, redirects, auth negotiation or connection reuse. */
static int parse_headers(reader_t *rd, size_t *length)
{
    char *line = (char *)rd->bytes;
    const size_t n = rd->pos;
    if (n < 16 || memchr(line, 0, n)) return 0;
    line[n - 2] = 0; /* CR of the blank line; keep the body intact. */
    char *next = strstr(line, "\r\n");
    if (!next || next - line < 12 || (memcmp(line, "HTTP/1.1 ", 9) && memcmp(line, "HTTP/1.0 ", 9))) return 0;
    for (size_t i = 9; i < 12; i++) if (line[i] < '0' || line[i] > '9') return 0;
    if (next - line > 12 && line[12] != ' ') return 0;
    for (char *p = line + 12; p < next; p++) if ((unsigned char)*p < 32 || *p == 127) return 0;
    const int status = (line[9] - '0') * 100 + (line[10] - '0') * 10 + line[11] - '0';
    if (status < 200 || status > 599) return 0;
    if (status != 200) return status;
    bool type = false, len = false, chunked = false;
    for (line = next + 2; *line; line = next + 2) {
        next = strstr(line, "\r\n");
        if (!next) return 0;
        *next = 0;
        char *v = line;
        while (header_name_byte((unsigned char)*v)) v++;
        if (v == line || *v != ':') return 0;
        *v++ = 0;
        for (char *p = v; *p; p++) if (((unsigned char)*p < 32 && *p != '\t') || *p == 127) return 0;
        while (*v == ' ' || *v == '\t') v++;
        char *end = next;
        while (end > v && (end[-1] == ' ' || end[-1] == '\t')) *--end = 0;
        if (!strcasecmp(line, "Content-Type")) {
#ifdef FLASHDUCK_VOICE_DR01
            if (type || strcasecmp(v, "application/octet-stream")) return 0;
#else
            if (type || (strcasecmp(v, "text/event-stream") && strcasecmp(v, "text/event-stream; charset=utf-8"))) return 0;
#endif
            type = true;
        } else if (!strcasecmp(line, "Content-Length")) {
            if (len || !decimal_length(v, length)) return 0;
            len = true;
        } else if (!strcasecmp(line, "Transfer-Encoding")) {
            if (chunked || strcasecmp(v, "chunked")) return 0;
            chunked = true;
        } else if (!strcasecmp(line, "Content-Encoding")) return 0;
    }
#ifdef FLASHDUCK_VOICE_DR01
    if (!type || !len || chunked) return 0;
#else
    if (!type || (len && chunked)) return 0;
    rd->chunked = chunked;
    rd->close_delimited = !chunked && !len;
#endif
    return 200;
}

#ifdef FLASHDUCK_VOICE_DR01
/* Exact-length body reader over the bytes already received with the header. */
static bool read_n(const request_t *r, reader_t *rd, size_t *remain, void *out, size_t n)
{
    uint8_t *dst = out;
    if (n > *remain) return false;
    while (n) {
        if (rd->pos == rd->used) {
            const ssize_t got = recv_tls(r, rd->bytes, sizeof(rd->bytes), until(r, IO_US));
            if (got <= 0 || (size_t)got > sizeof(rd->bytes)) return false;
            rd->pos = 0;
            rd->used = (size_t)got;
        }
        const size_t avail = rd->used - rd->pos;
        const size_t take = avail < n ? avail : n;
        memcpy(dst, rd->bytes + rd->pos, take);
        rd->pos += take;
        dst += take;
        n -= take;
        *remain -= take;
    }
    return true;
}

#else
/* nginx may split one event across many HTTP chunks or coalesce several.
 * A zero-sized terminal chunk and the SSE done event are independent. */
static int refill(const request_t *r, reader_t *rd)
{
    if (rd->pos < rd->used) return 1;
    /* meta precedes synthesis; its shared TTS budget is 18 s, longer than
     * the normal socket write timeout. The step deadline always wins. */
    const int64_t io_deadline = until(r, INT64_C(20000000));
    const ssize_t n = recv_tls(r, rd->bytes, sizeof(rd->bytes), io_deadline);
    if (n < 0 || (size_t)n > sizeof(rd->bytes)) {
        ESP_LOGW("duck.responses.voice", "SSE recv failed n=%d app=%d before_deadline=%d deadline_us=%lld",
                 (int)n, direct_app_ai_active(), esp_timer_get_time() < io_deadline,
                 (long long)io_deadline);
        return -1;
    }
    rd->pos = 0;
    rd->used = (size_t)n;
    return n ? 1 : 0;
}

static int next_byte(const request_t *r, reader_t *rd)
{
    return refill(r, rd) == 1 ? rd->bytes[rd->pos++] : -1;
}

static bool chunk_length(const request_t *r, reader_t *rd, size_t *length)
{
    size_t value = 0;
    for (unsigned i = 0; i <= 8; ++i) {
        int c = next_byte(r, rd);
        if (c == '\r' && i && next_byte(r, rd) == '\n') {
            *length = value;
            return true;
        }
        if (c >= '0' && c <= '9') c -= '0';
        else if (c >= 'a' && c <= 'f') c -= 'a' - 10;
        else if (c >= 'A' && c <= 'F') c -= 'A' - 10;
        else return false; /* This profile has no chunk extensions or trailers. */
        if (value > (BODY_CAP - (size_t)c) / 16u) return false;
        value = value * 16 + (size_t)c;
    }
    return false;
}

static bool read_stream(const request_t *r, reader_t *rd, size_t left, direct_voice_sse_t *s)
{
    size_t total = 0;
    do {
        if (rd->chunked) {
            if (!chunk_length(r, rd, &left) || left > BODY_CAP - total) return false;
            if (!left) return next_byte(r, rd) == '\r' && next_byte(r, rd) == '\n' && rd->pos == rd->used;
        }
        while (left || rd->close_delimited) {
            if (!r->active(r->deadline)) return false;
            const int rc = refill(r, rd);
            if (rc != 1) return rd->close_delimited && rc == 0;
            size_t n = rd->used - rd->pos;
            if (!rd->close_delimited && n > left) n = left;
            if (n > BODY_CAP - total || !direct_voice_sse_feed(s, rd->bytes + rd->pos, n)) return false;
            rd->pos += n;
            total += n;
            if (!rd->close_delimited) left -= n;
        }
        if (!rd->chunked) return rd->pos == rd->used;
        if (next_byte(r, rd) != '\r' || next_byte(r, rd) != '\n') return false;
    } while (r->active(r->deadline));
    return false;
}
#endif

/* Streaming base64 for the request body: only one 1 KiB block is held, so the
   ~8 KiB opus frame set never has to be encoded a second time in PSRAM. */
static bool write_b64(const request_t *r, const uint8_t *src, size_t n)
{
    static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    char buf[1024];
    bool ok = true;
    while (n && ok) {
        const size_t take = n > 768u ? 768u : n;
        size_t i = 0, j = 0;
        while (i < take) {
            const uint32_t a = src[i++];
            const bool two = i < take; const uint32_t b = two ? src[i++] : 0;
            const bool three = i < take; const uint32_t c = three ? src[i++] : 0;
            buf[j++] = b64[a >> 2];
            buf[j++] = b64[((a & 3u) << 4) | (b >> 4)];
            buf[j++] = two ? b64[((b & 15u) << 2) | (c >> 6)] : '=';
            buf[j++] = three ? b64[c & 63u] : '=';
        }
        ok = write_exact(r, buf, j);
        n -= take; src += take;
    }
    duck_voice_wipe(buf, sizeof(buf));
    return ok;
}

int direct_voice_exchange(const char *board_key_hex, const char *base_json, const char *continuation,
                          uint8_t **wav, bool (*active)(int64_t), int64_t deadline, duck_voice_step_t *step,
                          duck_voice_metadata_t check, void *context)
{
    if (!step || !check) return 0;
    *step = (duck_voice_step_t){0};
    const bool initial = !continuation;
    const size_t base_len = base_json ? strnlen(base_json, DUCK_VOICE_REQUEST_MAX + 1) : 0;
    if (!duck_board_key_valid(board_key_hex) || !active || !active(deadline) || base_len < 3 ||
        base_len > DUCK_VOICE_REQUEST_MAX || base_json[0] != '{' || base_json[base_len - 1] != '}' ||
        (initial ? (!wav || !*wav) : ((wav && *wav) || !duck_voice_token_valid(continuation)))) return 0;

    static const char audio_field[] = ",\"audio\":\"", cont_field[] = ",\"audio_continuation\":\"", end[] = "\"}";
    const char *field = initial ? audio_field : cont_field;
    const size_t field_len = initial ? sizeof(audio_field) - 1 : sizeof(cont_field) - 1;
    int status = 0;
    uint8_t *opus = NULL;
    size_t opus_len = 0;
    char *header = NULL;
    reader_t *rd = NULL;
#ifdef FLASHDUCK_VOICE_DR01
    uint8_t *model = NULL;
    size_t model_cap = 0;
#endif
    const size_t req_cap = DUCK_BOARD_AUTH_SIZE + 512u;
    request_t request = {esp_tls_init(), active, 0};
    const int64_t step_deadline = esp_timer_get_time() + DUCK_VOICE_STEP_BUDGET_US;
    request.deadline = step_deadline < deadline ? step_deadline : deadline;

    /* The whole turn is encoded before the request so Content-Length is exact. */
    if (initial) {
        if (DUCK_ASR_SAMPLES > DUCK_OPUS_MAX_SAMPLES) goto done;
        opus = heap_caps_malloc(DUCK_OPUS_MAX_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!opus) goto done;
        opus_len = duck_opus_encode_turn((const int16_t *)(*wav + 44), DUCK_ASR_SAMPLES, opus, DUCK_OPUS_MAX_BYTES);
        if (!opus_len || !active(request.deadline)) goto done;
    }
    const size_t audio_b64 = initial ? 4u * ((opus_len + 2u) / 3u) : DUCK_VOICE_CONT_LEN;
    const size_t json_len = base_len - 1 + field_len + audio_b64 + sizeof(end) - 1;
    if (json_len > (initial ? DUCK_RESPONSES_REQUEST_MAX : DUCK_VOICE_REQUEST_MAX)) goto done;

    char key[37];
    uint8_t entropy[16];
    esp_fill_random(entropy, sizeof(entropy));
    duck_asr_uuid(key, entropy);
    header = malloc(req_cap);
    rd = calloc(1, sizeof(*rd));
    if (!header || !rd || !request.tls) goto done;
    const int head_len = snprintf(header, req_cap, "POST " DUCK_RESPONSES_PATH " HTTP/1.1\r\nHost: " DUCK_RESPONSES_HOST
        "\r\nAuthorization: " DUCK_BOARD_AUTH_SCHEME "%s\r\nIdempotency-Key: %s\r\nContent-Type: application/json"
        "\r\nContent-Length: %zu\r\nAccept: " DUCK_VOICE_ACCEPT "\r\nConnection: close\r\n\r\n", board_key_hex, key, json_len);
    if (head_len <= 0 || (size_t)head_len >= req_cap) goto done;
    if (!connect_tls(&request)) goto done;
    if (!write_exact(&request, header, (size_t)head_len)) goto done;
    duck_voice_wipe(header, req_cap); free(header); header = NULL;
    if (!write_exact(&request, base_json, base_len - 1) || !write_exact(&request, field, field_len) ||
        (initial ? !write_b64(&request, opus, opus_len) : !write_exact(&request, continuation, DUCK_VOICE_CONT_LEN)) ||
        !write_exact(&request, end, sizeof(end) - 1)) goto done;
    atomic_store(&waiting_for_reply, true);
    if (initial) { duck_voice_wipe(*wav, DUCK_ASR_WAV_SIZE); free(*wav); *wav = NULL; }
    if (opus) { duck_voice_wipe(opus, DUCK_OPUS_MAX_BYTES); free(opus); opus = NULL; }

    size_t remain = 0;
    if (!read_headers(&request, rd) || !active(request.deadline)) goto done;
    status = parse_headers(rd, &remain);
    if (status != 200) goto done;
    status = 0;

#ifndef FLASHDUCK_VOICE_DR01
    direct_voice_sse_t *s = heap_caps_malloc(sizeof(*s), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s) goto done;
    memset(s, 0, sizeof(*s));
    s->step = step;
    s->check = check;
    s->context = context;
    s->active = active;
    s->deadline = request.deadline;
    s->initial = initial;
    const bool complete = read_stream(&request, rd, remain, s);
    if (direct_voice_sse_end(s, complete)) status = 200;
    else ESP_LOGW("duck.responses.voice", "SSE failed: meta=%d pcm=%u done=%d http_complete=%d",
                  s->meta, (unsigned)s->total_pcm, s->done, complete);
    duck_voice_wipe(s, sizeof(*s));
    free(s);
#else
    uint8_t frame_header[DUCK_DR01_HEADER_BYTES];
    const size_t body_length = remain;
    if (!read_n(&request, rd, &remain, frame_header, sizeof(frame_header))) goto done;
    duck_dr01_frame_t frame;
    if (!duck_dr01_header_parse(frame_header, body_length, &frame)) goto done;
    if (frame.transcript > DUCK_VOICE_TRANSCRIPT_MAX) goto done;
    model_cap = frame.model + 1u;
    model = heap_caps_malloc(model_cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!model) goto done;
    if (frame.model && !read_n(&request, rd, &remain, model, frame.model)) goto done;
    model[frame.model] = 0;
    if (frame.transcript && !read_n(&request, rd, &remain, step->transcript, frame.transcript)) goto done;
    step->transcript[frame.transcript] = 0;
    if (frame.continuation && !read_n(&request, rd, &remain, step->continuation, frame.continuation)) goto done;
    step->continuation[frame.continuation] = 0;
    if (memchr(model, 0, frame.model) || memchr(step->transcript, 0, frame.transcript) ||
        memchr(step->continuation, 0, frame.continuation) || !active(request.deadline) ||
        !check(context, (const char *)model, step)) goto done;

    if (frame.pcm) {
        step->clip.data = heap_caps_calloc(1, frame.pcm, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!step->clip.data) goto done;
        step->clip.bytes = frame.pcm;
        if (!read_n(&request, rd, &remain, step->clip.data, frame.pcm)) goto done;
    }
    /* The sink must never see a partial frame or audio from a tool step. */
    if (!remain && rd->pos == rd->used && active(request.deadline)) status = 200;
#endif
 done:
    atomic_store(&waiting_for_reply, false);
    if (request.tls) esp_tls_conn_destroy(request.tls);
    if (header) { duck_voice_wipe(header, req_cap); free(header); }
    if (rd) { duck_voice_wipe(rd, sizeof(*rd)); free(rd); }
#ifdef FLASHDUCK_VOICE_DR01
    if (model) { duck_voice_wipe(model, model_cap); free(model); }
#endif
    if (opus) { duck_voice_wipe(opus, DUCK_OPUS_MAX_BYTES); free(opus); }
    if (status != 200) duck_voice_step_clear(step);
    return status;
}
