#pragma once
#include <cstdint>

using BaseType_t = int;
inline constexpr BaseType_t pdPASS = 1;

using TickType_t = uint32_t;
inline constexpr BaseType_t pdTRUE = 1;
inline constexpr TickType_t portMAX_DELAY = UINT32_MAX;
