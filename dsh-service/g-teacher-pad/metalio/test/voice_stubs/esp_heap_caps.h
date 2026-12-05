#pragma once

#include <cstddef>

inline constexpr unsigned MALLOC_CAP_SPIRAM = 1;
inline constexpr unsigned MALLOC_CAP_8BIT = 2;
void* heap_caps_malloc(size_t bytes, unsigned caps);
void heap_caps_free(void* p);
