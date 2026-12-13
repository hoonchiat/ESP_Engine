// esp_timer.h shim - microsecond monotonic clock (QueryPerformanceCounter).
#pragma once

#include <stdint.h>

// Microseconds since process start. Monotonic, high-resolution.
int64_t esp_timer_get_time(void);
