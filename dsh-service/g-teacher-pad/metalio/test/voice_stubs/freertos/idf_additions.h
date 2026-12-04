#pragma once
#include "task.h"

BaseType_t xTaskCreateWithCaps(TaskFunction_t fn, const char* name, uint32_t stack, void* arg,
                              unsigned priority, TaskHandle_t* handle, unsigned caps);
void vTaskDeleteWithCaps(TaskHandle_t task);
