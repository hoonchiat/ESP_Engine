// freertos/task.h shim - tasks map to Win32 threads (see src/os_win.c).
#pragma once

#include "freertos/FreeRTOS.h"

#define tskNO_AFFINITY  ((BaseType_t)0x7fffffff)

typedef void *TaskHandle_t;
typedef void (*TaskFunction_t)(void *);

BaseType_t xTaskCreate(TaskFunction_t fn, const char *name, uint32_t stack_depth,
                       void *arg, UBaseType_t priority, TaskHandle_t *out_handle);

// Core affinity is ignored on Windows; signature kept for source compatibility.
BaseType_t xTaskCreatePinnedToCore(TaskFunction_t fn, const char *name, uint32_t stack_depth,
                                   void *arg, UBaseType_t priority, TaskHandle_t *out_handle,
                                   BaseType_t core_id);

void       vTaskDelay(TickType_t ticks);
void       vTaskDelayUntil(TickType_t *prev_wake, TickType_t increment);  // periodic
void       vTaskDelete(TaskHandle_t handle);   // NULL == the calling task
TickType_t xTaskGetTickCount(void);

// Single logical scheduler on Windows -> always "core 0".
static inline BaseType_t xPortGetCoreID(void) { return 0; }

// Direct-to-task notifications (used as a lightweight binary/counting signal):
// a producer calls xTaskNotifyGive(task); the task blocks in ulTaskNotifyTake.
uint32_t   ulTaskNotifyTake(BaseType_t clear_on_exit, TickType_t timeout);
BaseType_t xTaskNotifyGive(TaskHandle_t handle);
