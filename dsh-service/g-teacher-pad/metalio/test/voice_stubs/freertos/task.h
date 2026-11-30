#pragma once

#include "FreeRTOS.h"
#include <cstdint>

using TaskFunction_t = void (*)(void*);
using TaskHandle_t = void*;
BaseType_t xTaskCreate(TaskFunction_t fn, const char* name, uint32_t stack, void* arg,
                       unsigned priority, TaskHandle_t* handle);
void vTaskDelete(TaskHandle_t task);
