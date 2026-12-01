#pragma once
#include <cstddef>
using nvs_handle_t = int;
inline constexpr int ESP_OK = 0, ESP_FAIL = -1, ESP_ERR_INVALID_SIZE = -2, ESP_ERR_NVS_NOT_FOUND = -3;
inline constexpr int NVS_READONLY = 0, NVS_READWRITE = 1;
int nvs_flash_init_partition(const char*);
int nvs_open_from_partition(const char*, const char*, int, nvs_handle_t*);
int nvs_get_blob(nvs_handle_t, const char*, void*, size_t*);
int nvs_set_blob(nvs_handle_t, const char*, const void*, size_t);
int nvs_commit(nvs_handle_t);
void nvs_close(nvs_handle_t);
