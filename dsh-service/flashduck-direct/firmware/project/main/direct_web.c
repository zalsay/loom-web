#include "direct_web.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "direct_app.h"
#include "direct_hotspot.h"
#include "esp_http_server.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"

#define AP_HOST DIRECT_HOTSPOT_HOST
#define AP_ORIGIN "http://" AP_HOST
#define CSRF_HEADER "X-FlashDuck-CSRF"
#define CSRF_MARKER "@@FLASHDUCK_CSRF@@"
#define NONCE_MARKER "@@FLASHDUCK_NONCE@@"
#define TOKEN_LEN 32
#define MOVE_GUARD_US INT64_C(750000)
#define PAIR_GUARD_US INT64_C(10000000)

/* CMake: EMBED_TXTFILES "gamepad.html" (includes a trailing NUL). */
extern const char gamepad_html[] __asm__("_binary_gamepad_html_start");

static httpd_handle_t s_server;
static char s_csrf[TOKEN_LEN + 1];
/* ESP HTTP Server dispatches synchronous handlers serially on its own task. */
static int64_t s_next_move_us;
static int64_t s_next_pair_us;

static void random_token(char out[TOKEN_LEN + 1])
{
    static const char hex[] = "0123456789abcdef";
    uint8_t bytes[TOKEN_LEN / 2];
    esp_fill_random(bytes, sizeof(bytes));
    for (size_t i = 0; i < sizeof(bytes); ++i) {
        out[2 * i] = hex[bytes[i] >> 4];
        out[2 * i + 1] = hex[bytes[i] & 15];
    }
    out[TOKEN_LEN] = '\0';
}

static esp_err_t common_headers(httpd_req_t *req)
{
    if (httpd_resp_set_hdr(req, "Cache-Control", "no-store") != ESP_OK ||
        httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff") != ESP_OK ||
        httpd_resp_set_hdr(req, "X-Frame-Options", "DENY") != ESP_OK ||
        httpd_resp_set_hdr(req, "Referrer-Policy", "no-referrer") != ESP_OK) {
        return ESP_FAIL;
    }
    return ESP_OK;
}

static esp_err_t reply_json(httpd_req_t *req, const char *status, const char *body)
{
    if (common_headers(req) != ESP_OK || httpd_resp_set_status(req, status) != ESP_OK ||
        httpd_resp_set_type(req, "application/json") != ESP_OK) {
        return ESP_FAIL;
    }
    return httpd_resp_sendstr(req, body);
}

/* Non-success handlers close the session after responding, especially when an
 * invalid body length means we intentionally did not read the request body. */
static esp_err_t reject(httpd_req_t *req, const char *status, const char *body)
{
    (void)reply_json(req, status, body);
    return ESP_FAIL;
}

static bool header_is(httpd_req_t *req, const char *key, const char *a, const char *b)
{
    char value[64];
    return httpd_req_get_hdr_value_str(req, key, value, sizeof(value)) == ESP_OK &&
           (!strcmp(value, a) || (b != NULL && !strcmp(value, b)));
}

static bool ap_host(httpd_req_t *req)
{
    /* Reject attacker-selected hostnames even if they resolve to the AP. */
    return header_is(req, "Host", AP_HOST, AP_HOST ":80");
}

static bool authorized_post(httpd_req_t *req)
{
    char token[TOKEN_LEN + 1];
    if (!ap_host(req)) {
        return false;
    }
    if (httpd_req_get_hdr_value_len(req, "Origin") != 0 &&
        !header_is(req, "Origin", AP_ORIGIN, AP_ORIGIN ":80")) {
        return false;
    }
    if (httpd_req_get_hdr_value_len(req, "Sec-Fetch-Site") != 0 &&
        !header_is(req, "Sec-Fetch-Site", "same-origin", NULL)) {
        return false;
    }
    if (httpd_req_get_hdr_value_len(req, CSRF_HEADER) != TOKEN_LEN ||
        httpd_req_get_hdr_value_str(req, CSRF_HEADER, token, sizeof(token)) != ESP_OK) {
        return false;
    }
    unsigned int diff = 0;
    for (size_t i = 0; i < TOKEN_LEN; ++i) {
        diff |= (unsigned char)token[i] ^ (unsigned char)s_csrf[i];
    }
    return diff == 0;
}

static bool has_body_size(httpd_req_t *req, size_t wanted)
{
    return req->content_len == wanted && httpd_req_get_hdr_value_len(req, "Transfer-Encoding") == 0;
}

static esp_err_t gamepad_get(httpd_req_t *req)
{
    if (strcmp(req->uri, "/") != 0 || !ap_host(req) || !has_body_size(req, 0)) {
        return reject(req, "400 Bad Request", "{\"error\":\"bad_request\"}");
    }
    const char *csrf = strstr(gamepad_html, CSRF_MARKER);
    const char *style = csrf ? strstr(csrf + sizeof(CSRF_MARKER) - 1, NONCE_MARKER) : NULL;
    const char *script = style ? strstr(style + sizeof(NONCE_MARKER) - 1, NONCE_MARKER) : NULL;
    if (!csrf || !style || !script) {
        return reject(req, "500 Internal Server Error", "{\"error\":\"bad_page\"}");
    }
    char nonce[TOKEN_LEN + 1];
    char csp[320];
    random_token(nonce);
    int n = snprintf(csp, sizeof(csp),
                     "default-src 'none'; style-src 'nonce-%s'; script-src 'nonce-%s'; "
                     "connect-src 'self'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'",
                     nonce, nonce);
    if (n < 0 || (size_t)n >= sizeof(csp) || common_headers(req) != ESP_OK ||
        httpd_resp_set_hdr(req, "Content-Security-Policy", csp) != ESP_OK ||
        httpd_resp_set_type(req, "text/html; charset=utf-8") != ESP_OK) {
        return ESP_FAIL;
    }

    const char *after_csrf = csrf + sizeof(CSRF_MARKER) - 1;
    const char *after_style = style + sizeof(NONCE_MARKER) - 1;
    const char *after_script = script + sizeof(NONCE_MARKER) - 1;
    if (httpd_resp_send_chunk(req, gamepad_html, csrf - gamepad_html) != ESP_OK ||
        httpd_resp_send_chunk(req, s_csrf, TOKEN_LEN) != ESP_OK ||
        httpd_resp_send_chunk(req, after_csrf, style - after_csrf) != ESP_OK ||
        httpd_resp_send_chunk(req, nonce, TOKEN_LEN) != ESP_OK ||
        httpd_resp_send_chunk(req, after_style, script - after_style) != ESP_OK ||
        httpd_resp_send_chunk(req, nonce, TOKEN_LEN) != ESP_OK ||
        httpd_resp_sendstr_chunk(req, after_script) != ESP_OK) {
        return ESP_FAIL;
    }
    return httpd_resp_send_chunk(req, NULL, 0);
}

static esp_err_t move_post(httpd_req_t *req)
{
    if (strcmp(req->uri, "/api/move") != 0 || !authorized_post(req)) {
        return reject(req, "403 Forbidden", "{\"error\":\"forbidden\"}");
    }
    if (!has_body_size(req, 1) || !header_is(req, "Content-Type", "text/plain", NULL)) {
        return reject(req, "400 Bad Request", "{\"error\":\"bad_move\"}");
    }
    char direction;
    const int read = httpd_req_recv(req, &direction, 1);
    if (read != 1 || direction < '0' || direction > '2') {
        return reject(req, "400 Bad Request", "{\"error\":\"bad_move\"}");
    }
    int64_t now_us = esp_timer_get_time();
    if (now_us < s_next_move_us) {
        return reject(req, "429 Too Many Requests", "{\"error\":\"slow_down\"}");
    }
    s_next_move_us = now_us + MOVE_GUARD_US;
    if (!direct_app_move((uint8_t)(direction - '0'))) {
        return reject(req, "409 Conflict", "{\"error\":\"move_unavailable\"}");
    }
    return reply_json(req, "202 Accepted", "{\"accepted\":true}");
}

static esp_err_t pairing_post(httpd_req_t *req)
{
    if (strcmp(req->uri, "/api/pairing") != 0 || !authorized_post(req)) {
        return reject(req, "403 Forbidden", "{\"error\":\"forbidden\"}");
    }
    if (!has_body_size(req, 0)) {
        return reject(req, "400 Bad Request", "{\"error\":\"bad_pairing_request\"}");
    }
    int64_t now_us = esp_timer_get_time();
    if (now_us < s_next_pair_us) {
        return reject(req, "429 Too Many Requests", "{\"error\":\"slow_down\"}");
    }
    s_next_pair_us = now_us + PAIR_GUARD_US;
    uint32_t passkey = UINT32_MAX;
    if (direct_app_begin_pairing(&passkey) != ESP_OK) {
        return reject(req, "409 Conflict", "{\"error\":\"pairing_unavailable\"}");
    }
    if (passkey > 999999) {
        return reject(req, "500 Internal Server Error", "{\"error\":\"invalid_passkey\"}");
    }
    char body[24];
    int n = snprintf(body, sizeof(body), "{\"passkey\":\"%06lu\"}", (unsigned long)passkey);
    if (n < 0 || (size_t)n >= sizeof(body)) {
        return ESP_FAIL;
    }
    return reply_json(req, "200 OK", body);
}

esp_err_t direct_web_start(const char *ssid, const char *password)
{
    static const httpd_uri_t routes[] = {
        {.uri = "/", .method = HTTP_GET, .handler = gamepad_get},
        {.uri = "/api/move", .method = HTTP_POST, .handler = move_post},
        {.uri = "/api/pairing", .method = HTTP_POST, .handler = pairing_post},
    };
    if (s_server != NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (ssid == NULL || password == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    wifi_config_t ap = {0};
    size_t ssid_len = strnlen(ssid, sizeof(ap.ap.ssid) + 1);
    size_t password_len = strnlen(password, sizeof(ap.ap.password));
    if (ssid_len == 0 || ssid_len > sizeof(ap.ap.ssid) ||
        password_len < 8 || password_len >= sizeof(ap.ap.password)) {
        return ESP_ERR_INVALID_ARG;
    }
    for (size_t i = 0; i < password_len; ++i) {
        if ((unsigned char)password[i] < 0x20 || (unsigned char)password[i] > 0x7e) {
            return ESP_ERR_INVALID_ARG;
        }
    }
    memcpy(ap.ap.ssid, ssid, ssid_len);
    ap.ap.ssid_len = (uint8_t)ssid_len;
    memcpy(ap.ap.password, password, password_len);
    ap.ap.channel = 1;
    ap.ap.authmode = WIFI_AUTH_WPA2_PSK;
    ap.ap.pairwise_cipher = WIFI_CIPHER_TYPE_CCMP;
    ap.ap.pmf_cfg.capable = true;
    ap.ap.pmf_cfg.required = true;
    ap.ap.max_connection = 1;

    wifi_init_config_t wifi = WIFI_INIT_CONFIG_DEFAULT();
    wifi.nvs_enable = 0;
    esp_err_t err = esp_wifi_init(&wifi);
    if (err != ESP_OK) {
        return err;
    }
    bool wifi_started = false;
    esp_netif_t *ap_if = NULL;
    esp_netif_config_t ap_if_config = ESP_NETIF_DEFAULT_WIFI_AP();
    ap_if = esp_netif_new(&ap_if_config);
    if (ap_if == NULL) {
        err = ESP_ERR_NO_MEM;
        goto failed;
    }
    err = esp_netif_attach_wifi_ap(ap_if);
    if (err != ESP_OK) goto failed;
    err = esp_wifi_set_default_wifi_ap_handlers();
    if (err != ESP_OK) goto failed;
    err = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    if (err != ESP_OK) goto failed;
    err = esp_wifi_set_mode(WIFI_MODE_AP);
    if (err != ESP_OK) goto failed;
    err = esp_wifi_set_config(WIFI_IF_AP, &ap);
    if (err != ESP_OK) goto failed;
    err = esp_wifi_start();
    if (err != ESP_OK) goto failed;
    wifi_started = true;

    /* Generate only after enabling the Wi-Fi RF entropy source. */
    random_token(s_csrf);
    s_next_move_us = 0;
    s_next_pair_us = 0;
    httpd_config_t http = HTTPD_DEFAULT_CONFIG();
    http.stack_size = 6144;
    http.max_req_hdr_len = 1536;
    http.max_uri_len = 64;
    http.max_open_sockets = 4;
    http.max_uri_handlers = sizeof(routes) / sizeof(routes[0]);
    http.backlog_conn = 3;
    http.lru_purge_enable = true;
    http.recv_wait_timeout = 2;
    http.send_wait_timeout = 2;
    err = httpd_start(&s_server, &http);
    if (err != ESP_OK) goto failed;
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); ++i) {
        err = httpd_register_uri_handler(s_server, &routes[i]);
        if (err != ESP_OK) goto failed;
    }
    return ESP_OK;

failed:
    if (s_server != NULL) {
        (void)httpd_stop(s_server);
        s_server = NULL;
    }
    memset(s_csrf, 0, sizeof(s_csrf));
    if (wifi_started) {
        (void)esp_wifi_stop();
    }
    if (ap_if != NULL) {
        esp_netif_destroy_default_wifi(ap_if);
    }
    (void)esp_wifi_deinit();
    return err;
}
