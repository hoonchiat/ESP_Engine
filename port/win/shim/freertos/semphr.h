// freertos/semphr.h shim - mutex semaphores map to a Win32 mutex (src/os_win.c).
#pragma once

#include "freertos/FreeRTOS.h"

typedef void *SemaphoreHandle_t;

SemaphoreHandle_t xSemaphoreCreateMutex(void);
void              vSemaphoreDelete(SemaphoreHandle_t sem);

// timeout is in ticks (ms); portMAX_DELAY blocks indefinitely.
BaseType_t xSemaphoreTake(SemaphoreHandle_t sem, TickType_t timeout);
BaseType_t xSemaphoreGive(SemaphoreHandle_t sem);
