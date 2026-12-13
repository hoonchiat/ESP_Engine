// freertos/FreeRTOS.h shim - base types and tick macros for the Win32 port.
#pragma once

#include <stdint.h>

typedef int          BaseType_t;
typedef unsigned int UBaseType_t;
typedef uint32_t     TickType_t;

#define pdTRUE   ((BaseType_t)1)
#define pdFALSE  ((BaseType_t)0)
#define pdPASS   ((BaseType_t)1)
#define pdFAIL   ((BaseType_t)0)

// The shim runs the tick at 1 kHz (1 ms), so ticks == milliseconds.
#define configTICK_RATE_HZ    1000
#define portTICK_PERIOD_MS    ((TickType_t)1)
#define portMAX_DELAY         ((TickType_t)0xffffffffUL)
#define pdMS_TO_TICKS(ms)     ((TickType_t)(ms))

// FreeRTOS SMP critical-section spinlock (used by web_api.c's rate limiter). In
// this shim every HTTP handler runs on the single httpd thread, so the guarded
// state is never touched concurrently -> the enter/exit are no-ops that still
// reference the mux so it isn't flagged unused.
typedef struct { int unlocked; } portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED  { 1 }
#define portENTER_CRITICAL(mux)       ((void)(mux))
#define portEXIT_CRITICAL(mux)        ((void)(mux))
