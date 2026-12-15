/* Compile with production direct_pairing.c plus the host declarations in test-pairing-wire.py. */
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#include "direct_pairing.c"

enum scenario { FRESH, BOUND, PENDING, RETRY, RECONNECT, SHORT_KEY, LONG_KEY, BAD_KEY, COMMIT_FAIL };
static enum scenario scenario;
static int step, requests, generated, committed, cursor, opens;
static int64_t now = 10000000;
static char route[8];
static unsigned char stored[32];
static jmp_buf finished;

int64_t esp_timer_get_time(void) { return now; }
void esp_fill_random(void *buf, size_t size)
{
    assert(size == sizeof(stored));
    memset(buf, 0xab, size);
    ++generated;
}
int nvs_open(const char *name, int mode, nvs_handle_t *h)
{
    assert(!strcmp(name, "duck_pairing") && mode == NVS_READWRITE);
    ++opens;
    *h = 1;
    return ESP_OK;
}
int nvs_get_blob(nvs_handle_t h, const char *name, void *buf, size_t *size)
{
    assert(h == 1 && !strcmp(name, "board_key") && *size == sizeof(stored));
    if (scenario == BAD_KEY) return ESP_ERR_INVALID_STATE;
    if (scenario == LONG_KEY) return ESP_ERR_INVALID_SIZE;
    if (scenario == SHORT_KEY) { *size = 31; memset(buf, 0xab, *size); return ESP_OK; }
    if (!committed) return ESP_ERR_NVS_NOT_FOUND;
    memcpy(buf, stored, *size);
    return ESP_OK;
}
int nvs_set_blob(nvs_handle_t h, const char *name, const void *p, size_t size)
{
    assert(h == 1 && !strcmp(name, "board_key") && size == sizeof(stored) && !committed);
    memcpy(stored, p, size);
    return ESP_OK;
}
int nvs_commit(nvs_handle_t h)
{
    assert(h == 1);
    unsigned char unpublished[DUCK_BOARD_KEY_BYTES];
    assert(!direct_pairing_identity_init() && !direct_pairing_copy_key(unpublished));
    if (scenario == COMMIT_FAIL) return ESP_ERR_INVALID_STATE;
    ++committed;
    return ESP_OK;
}
void nvs_close(nvs_handle_t h) { assert(h == 1); }

static esp_http_client_config_t cfg;
static const char *body;
int esp_crt_bundle_attach(void *conf) { (void)conf; return ESP_OK; }
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *c)
{
    assert(c->method == HTTP_METHOD_POST && c->transport_type == HTTP_TRANSPORT_OVER_SSL &&
           c->crt_bundle_attach == esp_crt_bundle_attach && c->disable_auto_redirect);
    assert(!strncmp(c->url, PAIR_BASE, sizeof(PAIR_BASE) - 1));
    strcpy(route, c->url + sizeof(PAIR_BASE) - 1);
    cfg = *c;
    cursor = 0;
    return 1;
}
int esp_http_client_set_header(int c, const char *name, const char *v)
{
    assert(c == 1);
    assert((!strcmp(name, "Content-Type") && !strcmp(v, "application/json")) ||
           (!strcmp(name, "Accept") && !strcmp(v, "application/json")) ||
           (!strcmp(name, "Accept-Encoding") && !strcmp(v, "identity")));
    return ESP_OK;
}
int esp_http_client_open(int c, int len) { assert(c == 1 && len == 81); return ESP_OK; }
int esp_http_client_write(int c, const char *data, int len)
{
    assert(c == 1 && len == 81 && strncmp(data, "{\"device_key\":\"", 15) == 0);
    for (int i = 15; i < 79; i += 2) assert(data[i] == 'a' && data[i + 1] == 'b');
    assert(!memcmp(data + 79, "\"}", 2));
    ++requests;
    return len;
}
int64_t esp_http_client_fetch_headers(int c)
{
    assert(c == 1);
    esp_http_client_event_t e = {HTTP_EVENT_ON_HEADER, "Content-Type", "application/json; charset=utf-8", cfg.user_data};
    assert(cfg.event_handler(&e) == ESP_OK);
    const bool start = !strcmp(route, "start");
    static const char *bound = "{\"data\":{\"state\":\"bound\"}}";
    static const char *pending = "{\"data\":{\"state\":\"pending\",\"code\":\"0123\",\"expires_in\":180}}";
    assert(start || !strcmp(route, "status"));
    if (scenario == BOUND) {
        assert(start && requests == 1);
        body = bound;
    } else if (scenario == RETRY) {
        assert(start);
        body = requests == 1 ? "{}" : requests == 2 ?
            "{\"data\":{\"state\":\"pending\",\"code\":\"0123\",\"expires_in\":1}}" : pending;
    } else if (scenario == RECONNECT) {
        assert(start && requests <= 2);
        if (requests == 1) direct_pairing_online(false);
        body = pending;
    } else if (scenario == PENDING) {
        assert(start && requests == 1);
        body = "{\"data\":{\"state\":\"pending\",\"code\":\"0123\",\"expires_in\":137}}";
        now += 300000; /* The request latency must not extend the code. */
    } else {
        switch (requests) {
        case 1:
            assert(start);
            body = pending;
            break;
        case 2:
            assert(!start);
            body = pending; /* A stale TTL cannot extend the local deadline. */
            break;
        case 3:
            assert(start);
            body = "{\"data\":{\"state\":\"pending\",\"code\":\"8001\",\"expires_in\":180}}";
            break;
        case 4:
            assert(!start);
            body = bound;
            break;
        default: assert(!"unexpected network request");
        }
    }
    return (int64_t)strlen(body);
}
int esp_http_client_get_status_code(int c)
{
    assert(c == 1);
    return (scenario == RETRY && requests == 1) ? 503 : 200;
}
int esp_http_client_read(int c, char *out, int len)
{
    assert(c == 1 && len == 1);
    if (!body[cursor]) return 0;
    *out = body[cursor++];
    return 1;
}
int esp_http_client_is_complete_data_received(int c) { assert(c == 1); return !body[cursor]; }
void esp_http_client_cleanup(int c) { assert(c == 1); }

static void expect(direct_pairing_view_t state, const char *expected, unsigned seconds)
{
    char code[DIRECT_PAIRING_CODE_LEN + 1];
    unsigned ttl;
    assert(direct_pairing_view(code, &ttl) == state);
    assert(!strcmp(code, expected) && ttl == seconds);
}

void vTaskDelay(int delay)
{
    assert(delay == 100);
    const int phase = step++;
    if (phase <= 1) {
        assert(!requests && opens == 1);
        expect(DUCK_PAIR_HIDDEN, "", 0);
        if (phase == 0) {
            direct_pairing_online(true);
        } else {
            if (scenario == RECONNECT) direct_pairing_online(false);
            direct_pairing_request();
        }
        return;
    }
    if (scenario == RECONNECT) {
        if (phase == 2) {
            assert(!requests && opens == 1);
            expect(DUCK_PAIR_WIFI, "", 0);
            direct_pairing_online(true);
            return;
        }
        if (phase == 3) {
            assert(requests == 1);
            expect(DUCK_PAIR_WIFI, "", 0); /* Never publish late response. */
            direct_pairing_online(true);
            return;
        }
        assert(requests == 2);
        expect(DUCK_PAIR_CODE, "0123", 180);
        longjmp(finished, 1);
    }
    assert(generated == (scenario != BOUND) && committed == 1);
    if (scenario == BOUND) {
        assert(requests == 1);
        if (phase == 2) {
            expect(DUCK_PAIR_BOUND, "", 0);
            now += BOUND_NOTICE_US + POLL_US;
            return;
        }
        expect(DUCK_PAIR_HIDDEN, "", 0);
        longjmp(finished, 1);
    }
    if (scenario == PENDING) {
        assert(requests == 1);
        expect(DUCK_PAIR_CODE, "0123", 137);
        now += 700000;
        expect(DUCK_PAIR_CODE, "0123", 136);
        longjmp(finished, 1);
    }
    if (scenario == RETRY) {
        if (phase == 2 || phase == 3) {
            assert(requests == 1);
            expect(DUCK_PAIR_RETRY, "", 0);
            now += phase == 2 ? RETRY_US - 1 : 1;
            return;
        }
        if (phase == 4 || phase == 5) {
            assert(requests == 2);
            expect(DUCK_PAIR_CHECKING, "", 0);
            now += phase == 4 ? 2 * SECOND_US - 1 : 1;
            return;
        }
        assert(requests == 3);
        expect(DUCK_PAIR_CODE, "0123", 180);
        longjmp(finished, 1);
    }
    switch (phase) {
    case 2:
        assert(requests == 1);
        expect(DUCK_PAIR_CODE, "0123", 180);
        now += POLL_US;
        break;
    case 3:
        assert(requests == 2);
        expect(DUCK_PAIR_CODE, "0123", 174);
        now += 174 * SECOND_US - 1;
        expect(DUCK_PAIR_CODE, "0123", 1);
        ++now;
        expect(DUCK_PAIR_CHECKING, "", 0); /* UI expiry independent of reply. */
        break;
    case 4:
        assert(requests == 3);
        expect(DUCK_PAIR_CODE, "8001", 180);
        now += POLL_US;
        break;
    case 5:
        assert(requests == 4);
        expect(DUCK_PAIR_BOUND, "", 0);
        now += 180 * SECOND_US;
        break;
    case 6:
        assert(requests == 4);
        expect(DUCK_PAIR_HIDDEN, "", 0);
        longjmp(finished, 1);
    default: assert(!"unexpected polling step");
    }
}

int xTaskCreate(void (*task)(void *), const char *name, int stack, void *arg, int priority, TaskHandle_t *out)
{
    assert(task == pairing_worker && !strcmp(name, "duck_pair") && stack >= 8192 && !arg && priority == 3);
    *out = 1;
    return pdPASS;
}

int main(int argc, char **argv)
{
    const char *const cases[] = {"fresh", "bound", "pending", "retry", "reconnect", "short-key", "long-key", "bad-key", "commit-fail"};
    assert(argc == 2);
    size_t i = 0;
    while (i < sizeof(cases) / sizeof(*cases) && strcmp(cases[i], argv[1])) ++i;
    assert(i < sizeof(cases) / sizeof(*cases));
    scenario = (enum scenario)i;
    unsigned char loaded[DUCK_BOARD_KEY_BYTES];
    memset(loaded, 0xff, sizeof(loaded));
    assert(!direct_pairing_copy_key(loaded) && !opens);
    for (size_t b = 0; b < sizeof(loaded); ++b) assert(loaded[b] == 0);
    if (scenario >= SHORT_KEY) {
        assert(!direct_pairing_identity_init() && !direct_pairing_identity_init());
        assert(!direct_pairing_copy_key(loaded) && opens == 1 && !committed && !requests);
        assert(generated == (scenario == COMMIT_FAIL));
        printf("PASS identity fails closed: %s\n", argv[1]);
        return 0;
    }
    if (scenario == BOUND) { memset(stored, 0xab, sizeof(stored)); committed = 1; }
    assert(direct_pairing_identity_init() && direct_pairing_copy_key(loaded));
    assert(direct_pairing_identity_init() && opens == 1);
    assert(!memcmp(loaded, stored, sizeof(stored)));
    char model_key[DUCK_BOARD_KEY_HEX_LEN + 1], pairing_json[DIRECT_PAIRING_REQUEST_LEN + 1];
    duck_board_key_encode(loaded, model_key);
    direct_pairing_request_body(loaded, pairing_json);
    assert(duck_board_key_valid(model_key) && !memcmp(model_key, pairing_json + 15, DUCK_BOARD_KEY_HEX_LEN));
    wipe(loaded, sizeof(loaded));
    assert(direct_pairing_start() == ESP_OK);
    expect(DUCK_PAIR_HIDDEN, "", 0);
    if (!setjmp(finished)) pairing_worker(NULL);
    assert(direct_pairing_copy_key(loaded) && !memcmp(loaded, stored, sizeof(stored)) && opens == 1);
    assert(generated == (scenario != BOUND) && committed == 1);
    printf("PASS pairing worker: %s\n", argv[1]);
}
