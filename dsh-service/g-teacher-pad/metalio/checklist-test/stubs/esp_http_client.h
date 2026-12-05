#pragma once
using esp_err_t = int;
constexpr int ESP_OK = 0, ESP_FAIL = -1;
enum esp_http_client_method_t { HTTP_METHOD_GET, HTTP_METHOD_POST, HTTP_METHOD_DELETE };
constexpr int HTTP_EVENT_ON_DATA = 1;
struct esp_http_client_event_t { int event_id; void* user_data; const void* data; int data_len; };
struct esp_http_client_config_t {
    const char* url; esp_http_client_method_t method; int (*crt_bundle_attach)(void*);
    bool disable_auto_redirect; int timeout_ms; esp_err_t (*event_handler)(esp_http_client_event_t*); void* user_data;
};
void* esp_http_client_init(const esp_http_client_config_t*);
int esp_http_client_set_header(void*, const char*, const char*);
int esp_http_client_set_post_field(void*, const char*, int);
int esp_http_client_perform(void*);
bool esp_http_client_is_complete_data_received(void*);
int esp_http_client_get_status_code(void*);
void esp_http_client_cleanup(void*);
