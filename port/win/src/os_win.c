// os_win.c - FreeRTOS primitives on Win32.
//   tasks          -> _beginthreadex threads (core affinity ignored)
//   mutex          -> Win32 mutex object (owned, same-thread give; honours timeout)
//   task notify     -> per-task CRITICAL_SECTION + CONDITION_VARIABLE counter
//   delay / ticks   -> Sleep + esp_timer-derived millisecond tick
#include <windows.h>
#include <mmsystem.h>   // timeBeginPeriod/timeEndPeriod (link winmm)
#include <process.h>
#include <stdlib.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_timer.h"

// ---- timer resolution ----------------------------------------------------
// Windows' default scheduler tick is ~15.6 ms, so Sleep()-based pacing (the scan
// loop's vTaskDelayUntil, the ws broadcaster, net timeouts) would round to that
// granularity -- a 50 ms scan could jitter to 47-62 ms, and periods below ~16 ms
// could not be met at all. Raising the resolution to 1 ms makes Sleep() accurate
// to ~1 ms, so the scan cadence stays as tight and consistent as the FreeRTOS
// 1 kHz tick on the ESP. Done once before main (constructor); released at exit.
static void os_win_timer_end(void) { timeEndPeriod(1); }
static void __attribute__((constructor)) os_win_timer_begin(void) {
    timeBeginPeriod(1);
    atexit(os_win_timer_end);
}

// ---- mutex ---------------------------------------------------------------
SemaphoreHandle_t xSemaphoreCreateMutex(void) {
    HANDLE h = CreateMutex(NULL, FALSE, NULL);
    return (SemaphoreHandle_t)h;
}
void vSemaphoreDelete(SemaphoreHandle_t sem) {
    if (sem) CloseHandle((HANDLE)sem);
}
BaseType_t xSemaphoreTake(SemaphoreHandle_t sem, TickType_t timeout) {
    if (!sem) return pdFALSE;
    DWORD ms = (timeout == portMAX_DELAY) ? INFINITE : (DWORD)timeout;
    DWORD r = WaitForSingleObject((HANDLE)sem, ms);
    return (r == WAIT_OBJECT_0 || r == WAIT_ABANDONED) ? pdTRUE : pdFALSE;
}
BaseType_t xSemaphoreGive(SemaphoreHandle_t sem) {
    if (!sem) return pdFALSE;
    return ReleaseMutex((HANDLE)sem) ? pdTRUE : pdFALSE;
}

// ---- tasks ---------------------------------------------------------------
typedef struct win_task {
    HANDLE             thread;
    TaskFunction_t     fn;
    void              *arg;
    CRITICAL_SECTION   notify_lock;
    CONDITION_VARIABLE notify_cv;
    volatile uint32_t  notify_count;
} win_task_t;

static __thread win_task_t *s_current_task;

static unsigned __stdcall task_trampoline(void *p) {
    win_task_t *t = (win_task_t *)p;
    s_current_task = t;
    t->fn(t->arg);
    return 0;
}

static BaseType_t create_task(TaskFunction_t fn, void *arg, TaskHandle_t *out) {
    win_task_t *t = (win_task_t *)calloc(1, sizeof *t);
    if (!t) return pdFAIL;
    t->fn = fn;
    t->arg = arg;
    InitializeCriticalSection(&t->notify_lock);
    InitializeConditionVariable(&t->notify_cv);
    t->notify_count = 0;
    uintptr_t h = _beginthreadex(NULL, 0, task_trampoline, t, 0, NULL);
    if (!h) {
        DeleteCriticalSection(&t->notify_lock);
        free(t);
        return pdFAIL;
    }
    t->thread = (HANDLE)h;
    if (out) *out = (TaskHandle_t)t;
    return pdPASS;
}

BaseType_t xTaskCreate(TaskFunction_t fn, const char *name, uint32_t stack_depth,
                       void *arg, UBaseType_t priority, TaskHandle_t *out) {
    (void)name; (void)stack_depth; (void)priority;
    return create_task(fn, arg, out);
}
BaseType_t xTaskCreatePinnedToCore(TaskFunction_t fn, const char *name, uint32_t stack_depth,
                                   void *arg, UBaseType_t priority, TaskHandle_t *out,
                                   BaseType_t core_id) {
    (void)name; (void)stack_depth; (void)priority; (void)core_id;
    return create_task(fn, arg, out);
}

void vTaskDelay(TickType_t ticks) { Sleep((DWORD)ticks); }

void vTaskDelayUntil(TickType_t *prev_wake, TickType_t increment) {
    TickType_t now = xTaskGetTickCount();
    TickType_t target = *prev_wake + increment;
    // Only sleep if the target is still in the future (signed compare handles wrap).
    if ((int32_t)(target - now) > 0) Sleep((DWORD)(target - now));
    *prev_wake = target;
}

void vTaskDelete(TaskHandle_t handle) {
    if (handle == NULL) {
        _endthreadex(0);   // delete self: end the calling thread
        return;
    }
    win_task_t *t = (win_task_t *)handle;
    if (t->thread) CloseHandle(t->thread);
    DeleteCriticalSection(&t->notify_lock);
    free(t);
}

TickType_t xTaskGetTickCount(void) {
    return (TickType_t)(esp_timer_get_time() / 1000);   // us -> ms (1 kHz tick)
}

// ---- direct-to-task notifications ---------------------------------------
uint32_t ulTaskNotifyTake(BaseType_t clear_on_exit, TickType_t timeout) {
    win_task_t *t = s_current_task;
    if (!t) return 0;
    EnterCriticalSection(&t->notify_lock);
    while (t->notify_count == 0) {
        DWORD ms = (timeout == portMAX_DELAY) ? INFINITE : (DWORD)timeout;
        if (!SleepConditionVariableCS(&t->notify_cv, &t->notify_lock, ms)) break;  // timed out
    }
    uint32_t v = t->notify_count;
    if (clear_on_exit) t->notify_count = 0;
    else if (t->notify_count) t->notify_count--;
    LeaveCriticalSection(&t->notify_lock);
    return v;
}
BaseType_t xTaskNotifyGive(TaskHandle_t handle) {
    win_task_t *t = (win_task_t *)handle;
    if (!t) return pdFAIL;
    EnterCriticalSection(&t->notify_lock);
    t->notify_count++;
    WakeConditionVariable(&t->notify_cv);
    LeaveCriticalSection(&t->notify_lock);
    return pdTRUE;
}
