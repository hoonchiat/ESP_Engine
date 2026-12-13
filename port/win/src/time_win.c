// time_win.c - microsecond monotonic clock via QueryPerformanceCounter.
#include <windows.h>
#include "esp_timer.h"

int64_t esp_timer_get_time(void) {
    static LARGE_INTEGER freq;
    static LARGE_INTEGER start;
    static int init = 0;
    LARGE_INTEGER now;
    if (!init) {
        QueryPerformanceFrequency(&freq);
        QueryPerformanceCounter(&start);
        init = 1;
    }
    QueryPerformanceCounter(&now);
    int64_t delta = now.QuadPart - start.QuadPart;
    // Split to avoid int64 overflow on long uptimes (delta*1e6 would wrap in ~10 days).
    int64_t sec = delta / freq.QuadPart;
    int64_t rem = delta % freq.QuadPart;
    return sec * 1000000LL + (rem * 1000000LL) / freq.QuadPart;
}
