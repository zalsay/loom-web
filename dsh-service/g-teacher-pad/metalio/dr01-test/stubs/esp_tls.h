#pragma once
#include <sys/types.h>
struct esp_tls_t {};
struct esp_tls_cfg_t { int (*crt_bundle_attach)(void*); int timeout_ms; bool non_block; };
constexpr ssize_t ESP_TLS_ERR_SSL_WANT_READ = -101;
constexpr ssize_t ESP_TLS_ERR_SSL_WANT_WRITE = -102;
esp_tls_t* esp_tls_init();
int esp_tls_conn_destroy(esp_tls_t*);
int esp_tls_conn_new_async(const char*, int, int, const esp_tls_cfg_t*, esp_tls_t*);
ssize_t esp_tls_conn_write(esp_tls_t*, const void*, size_t);
ssize_t esp_tls_conn_read(esp_tls_t*, void*, size_t);
