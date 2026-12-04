#pragma once

#include "FreeRTOS.h"
#include <cstdint>

using TaskFunction_t = void (*)(void*);
using TaskHandle_t = void*;
BaseType_t xTaskCreate(TaskFunction_t fn, const char* name, uint32_t stack, void* arg,
                       unsigned priority, TaskHandle_t* handle);
void vTaskDelete(TaskHandle_t task);

TaskHandle_t xTaskGetCurrentTaskHandle();
void xTaskNotifyGive(TaskHandle_t task);
uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t ticks);
void vTaskSuspend(TaskHandle_t task);
enum eTaskState { eRunning, eSuspended };
eTaskState eTaskGetState(TaskHandle_t task);
void vTaskDelay(TickType_t ticks);
