#pragma once

#include <cstddef>

enum { ESP_OK = 0, ESP_FAIL = -1, NVS_READONLY = 0 };
using nvs_handle_t = unsigned;
int nvs_flash_init_partition(const char* partition);
int nvs_open_from_partition(const char* partition, const char* name, int mode, nvs_handle_t* handle);
int nvs_get_str(nvs_handle_t handle, const char* key, char* value, size_t* size);
void nvs_close(nvs_handle_t handle);
