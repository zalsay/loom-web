#pragma once
#include <cstdint>
using TaskHandle_t = void*;
using TaskFunction_t = void (*)(void*);
int xTaskCreate(TaskFunction_t, const char*, uint32_t, void*, unsigned, TaskHandle_t*);
void vTaskDelete(TaskHandle_t);
void xTaskNotifyGive(TaskHandle_t);
uint32_t ulTaskNotifyTake(bool, unsigned);
