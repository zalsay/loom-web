#include "direct_pairing.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include <stdint.h>
#include <string.h>
#include <strings.h>

#define PAIR_BASE "https://pie.meetlife.com.cn/pi-api/api/devices/flashduck/pairing/"
#define POLL_US INT64_C(6000000)
#define RETRY_US INT64_C(10000000)
#define RETRY_MAX_US INT64_C(60000000)
#define SECOND_US INT64_C(1000000)
#define TIMEOUT_MS 3500
#define REQUEST_BUDGET_US INT64_C(8000000)
#define BOUND_NOTICE_US INT64_C(4000000)

static portMUX_TYPE guard = portMUX_INITIALIZER_UNLOCKED;
static TaskHandle_t worker;
static bool online, requested, identity_attempted, identity_ready;
static unsigned char board_key[DUCK_BOARD_KEY_BYTES];
static uint32_t epoch;
static direct_pairing_view_t visible;
static char visible_code[DIRECT_PAIRING_CODE_LEN + 1];
static int64_t visible_until;

static void wipe(void *buf, size_t size)
{
    volatile unsigned char *p = buf;
    while (size--) *p++ = 0;
}

/* In normal default NVS, independent of the replaceable duck_agent image.
 * Do not replace an unreadable key (that would orphan a bound record). */
static bool load_key(unsigned char key[DUCK_BOARD_KEY_BYTES])
{
    nvs_handle_t h;
    if (nvs_open("duck_pairing", NVS_READWRITE, &h) != ESP_OK) return false;
    size_t size = DUCK_BOARD_KEY_BYTES;
    esp_err_t err = nvs_get_blob(h, "board_key", key, &size);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        /* Start only after STA and time are ready; Wi-Fi provides hardware entropy. */
        esp_fill_random(key, DUCK_BOARD_KEY_BYTES);
        err = nvs_set_blob(h, "board_key", key, DUCK_BOARD_KEY_BYTES);
        if (err == ESP_OK) err = nvs_commit(h);
    } else if (err == ESP_OK && size != DUCK_BOARD_KEY_BYTES) {
        err = ESP_ERR_INVALID_SIZE;
    }
    nvs_close(h);
    return err == ESP_OK;
}

bool direct_pairing_identity_init(void)
{
    taskENTER_CRITICAL(&guard);
    const bool initialize = !identity_attempted;
    const bool ready = identity_ready;
    identity_attempted = true;
    taskEXIT_CRITICAL(&guard);
    if (!initialize) return ready;

    unsigned char key[DUCK_BOARD_KEY_BYTES];
    const bool loaded = load_key(key);
    if (loaded) {
        taskENTER_CRITICAL(&guard);
        memcpy(board_key, key, sizeof(board_key));
        identity_ready = true;
        taskEXIT_CRITICAL(&guard);
    }
    wipe(key, sizeof(key));
    return loaded;
}

bool direct_pairing_copy_key(unsigned char key[DUCK_BOARD_KEY_BYTES])
{
    taskENTER_CRITICAL(&guard);
    const bool ready = identity_ready;
    if (ready) memcpy(key, board_key, sizeof(board_key));
    taskEXIT_CRITICAL(&guard);
    if (!ready) wipe(key, sizeof(board_key));
    return ready;
}

static void set_view_locked(direct_pairing_view_t view, const char *code, int64_t until)
{
    visible = view;
    visible_until = until;
    if (code) memcpy(visible_code, code, sizeof(visible_code));
    else memset(visible_code, 0, sizeof(visible_code));
}

static bool live(uint32_t generation)
{
    taskENTER_CRITICAL(&guard);
    const bool valid = online && generation == epoch;
    taskEXIT_CRITICAL(&guard);
    return valid;
}

static void publish(uint32_t generation, direct_pairing_view_t view, const char *code, int64_t until)
{
    taskENTER_CRITICAL(&guard);
    if (online && generation == epoch) set_view_locked(view, code, until);
    taskEXIT_CRITICAL(&guard);
}

void direct_pairing_online(bool ready)
{
    taskENTER_CRITICAL(&guard);
    if (online != ready) {
        online = ready;
        ++epoch;
        if (!ready && visible != DUCK_PAIR_BOUND && visible != DUCK_PAIR_HIDDEN)
            set_view_locked(DUCK_PAIR_WIFI, NULL, 0);
    }
    taskEXIT_CRITICAL(&guard);
}

void direct_pairing_request(void)
{
    taskENTER_CRITICAL(&guard);
    requested = true;
    if (!online) set_view_locked(DUCK_PAIR_WIFI, NULL, 0);
    taskEXIT_CRITICAL(&guard);
}

direct_pairing_view_t direct_pairing_view(char code[DIRECT_PAIRING_CODE_LEN + 1], unsigned *seconds)
{
    const int64_t now = esp_timer_get_time();
    taskENTER_CRITICAL(&guard);
    /* Retire the code even if the worker is blocked in a network operation. */
    if (visible_until && now >= visible_until) {
        if (visible == DUCK_PAIR_CODE) set_view_locked(DUCK_PAIR_CHECKING, NULL, 0);
        else set_view_locked(DUCK_PAIR_HIDDEN, NULL, 0);
    }
    const direct_pairing_view_t view = visible;
    memcpy(code, visible_code, sizeof(visible_code));
    *seconds = view == DUCK_PAIR_CODE ? (unsigned)((visible_until - now + SECOND_US - 1) / SECOND_US) : 0;
    taskEXIT_CRITICAL(&guard);
    return view;
}

typedef struct { bool json_seen, json_ok, coding_seen; } headers_t;
static esp_err_t header(esp_http_client_event_t *event)
{
    if (event->event_id != HTTP_EVENT_ON_HEADER || !event->header_key) return ESP_OK;
    headers_t *h = event->user_data;
    if (!strcasecmp(event->header_key, "Content-Type")) {
        const char *v = event->header_value;
        h->json_ok = !h->json_seen && v && (!strcasecmp(v, "application/json") ||
                          !strcasecmp(v, "application/json; charset=utf-8"));
        h->json_seen = true;
    } else if (!strcasecmp(event->header_key, "Content-Encoding")) {
        h->coding_seen = true;
    }
    return ESP_OK;
}

static bool post(const unsigned char key[DUCK_BOARD_KEY_BYTES], bool start, uint32_t generation, direct_pairing_reply_t *reply)
{
    const int64_t deadline = esp_timer_get_time() + REQUEST_BUDGET_US;
    if (!live(generation)) return false;
    headers_t h = {0};
    const esp_http_client_config_t config = {
        .url = start ? PAIR_BASE "start" : PAIR_BASE "status", .method = HTTP_METHOD_POST,
        .transport_type = HTTP_TRANSPORT_OVER_SSL, .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = TIMEOUT_MS, .disable_auto_redirect = true, .max_authorization_retries = -1,
        .event_handler = header, .user_data = &h, .buffer_size = 512, .buffer_size_tx = 512,
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) return false;
    bool ok = false;
    char payload[DIRECT_PAIRING_REQUEST_LEN + 1];
    char response[DIRECT_PAIRING_REPLY_LIMIT + 1];
    if (esp_http_client_set_header(client, "Content-Type", "application/json") != ESP_OK ||
        esp_http_client_set_header(client, "Accept", "application/json") != ESP_OK ||
        esp_http_client_set_header(client, "Accept-Encoding", "identity") != ESP_OK ||
        esp_http_client_open(client, DIRECT_PAIRING_REQUEST_LEN) != ESP_OK) goto done;
    if (!live(generation) || esp_timer_get_time() >= deadline) goto done;
    direct_pairing_request_body(key, payload);
    const int sent = esp_http_client_write(client, payload, DIRECT_PAIRING_REQUEST_LEN);
    wipe(payload, sizeof(payload));
    if (sent != DIRECT_PAIRING_REQUEST_LEN || !live(generation) || esp_timer_get_time() >= deadline) goto done;
    const int64_t len = esp_http_client_fetch_headers(client);
    if (len < 0 || len > DIRECT_PAIRING_REPLY_LIMIT || !h.json_ok || h.coding_seen ||
        esp_http_client_get_status_code(client) != 200) goto done;
    size_t used = 0;
    /* Headers may already have cached a body marked complete. Drain first. */
    while (used <= DIRECT_PAIRING_REPLY_LIMIT && live(generation) && esp_timer_get_time() < deadline) {
        const int got = esp_http_client_read(client, response + used, 1);
        if (got < 0) goto done;
        if (got == 0) break;
        used += (size_t)got;
    }
    ok = used <= DIRECT_PAIRING_REPLY_LIMIT && live(generation) && esp_timer_get_time() < deadline &&
         esp_http_client_is_complete_data_received(client) && direct_pairing_parse(response, used, reply);
done:
    wipe(response, sizeof(response));
    esp_http_client_cleanup(client);
    return ok;
}

static void pairing_worker(void *unused)
{
    (void)unused;
    bool active = false;
    uint32_t last_generation = 0;
    int64_t code_until = 0, next = 0, retry = RETRY_US;
    char code[DIRECT_PAIRING_CODE_LEN + 1] = {0};
    for (;;) {
        taskENTER_CRITICAL(&guard);
        const bool connected = online;
        const uint32_t generation = epoch;
        const bool manual = requested;
        requested = false;
        taskEXIT_CRITICAL(&guard);
        if ((!active && manual) || generation != last_generation) {
            last_generation = generation;
            code_until = next = 0;
            retry = RETRY_US;
            wipe(code, sizeof(code));
        }
        active |= manual;
        const int64_t began = esp_timer_get_time();
        if (active && connected && (began >= next || (code_until && began >= code_until))) {
            const bool issue = !code_until || began >= code_until;
            if (issue) {
                code_until = 0;
                wipe(code, sizeof(code));
                publish(generation, DUCK_PAIR_CHECKING, NULL, 0);
            }
            unsigned char key[DUCK_BOARD_KEY_BYTES];
            direct_pairing_reply_t reply = {0};
            const bool ok = direct_pairing_copy_key(key) && post(key, issue, generation, &reply);
            wipe(key, sizeof(key));
            const int64_t finished = esp_timer_get_time();
            if (live(generation)) {
                /* The server floors the remaining TTL (except 1s); bound it
                 * using the request start and never extend an existing code. */
                int64_t until = began + reply.expires_in * SECOND_US;
                if (!issue && until > code_until) until = code_until;
                if (ok && reply.state == PAIR_WIRE_BOUND) {
                    active = false;
                    code_until = 0;
                    wipe(code, sizeof(code));
                    publish(generation, DUCK_PAIR_BOUND, NULL, finished + BOUND_NOTICE_US);
                } else if (ok && reply.state == PAIR_WIRE_PENDING && reply.expires_in > 1 && finished < until &&
                           (issue || !strcmp(code, reply.code))) {
                    code_until = until;
                    memcpy(code, reply.code, sizeof(code));
                    next = finished + POLL_US;
                    retry = RETRY_US;
                    publish(generation, DUCK_PAIR_CODE, code, code_until);
                } else {
                    code_until = 0;
                    wipe(code, sizeof(code));
                    if (ok && !issue) {
                        /* Code is gone or about to expire. Request a fresh code
                         * next; don't display zeros or let status renew a code. */
                        next = finished + (reply.state == PAIR_WIRE_PENDING ? 2 * SECOND_US : 0);
                        publish(generation, DUCK_PAIR_CHECKING, NULL, 0);
                    } else if (ok && reply.state == PAIR_WIRE_PENDING) {
                        next = finished + 2 * SECOND_US;
                        publish(generation, DUCK_PAIR_CHECKING, NULL, 0);
                    } else {
                        next = finished + retry;
                        retry = retry < RETRY_MAX_US / 2 ? retry * 2 : RETRY_MAX_US;
                        publish(generation, DUCK_PAIR_RETRY, NULL, 0);
                    }
                }
            }
            wipe(&reply, sizeof(reply));
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

esp_err_t direct_pairing_start(void)
{
    if (worker) return ESP_ERR_INVALID_STATE;
    return xTaskCreate(pairing_worker, "duck_pair", 8192, NULL, 3, &worker) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}
