// sys_win.c - esp_system / esp_heap_caps / esp_chip_info / esp_err_to_name.
#define _CRT_RAND_S          // must precede <stdlib.h> to expose rand_s (CSPRNG via RtlGenRandom)
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

#include "esp_system.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_chip_info.h"

void esp_restart(void) { exit(0); }

// Windows has effectively unbounded heap for this workload; report a healthy
// fixed figure (surfaced only in /api/health and the console).
uint32_t esp_get_free_heap_size(void)         { return 16u * 1024 * 1024; }
uint32_t esp_get_minimum_free_heap_size(void) { return 16u * 1024 * 1024; }

uint32_t esp_random(void) {
    unsigned int v = 0;
    if (rand_s(&v) != 0) v = (unsigned int)rand();   // CSPRNG; fall back only if it fails
    return (uint32_t)v;
}
void esp_fill_random(void *buf, size_t len) {
    uint8_t *p = (uint8_t *)buf;
    size_t i = 0;
    while (i < len) {
        unsigned int v = 0;
        if (rand_s(&v) != 0) v = (unsigned int)rand();
        size_t n = len - i;
        if (n > sizeof v) n = sizeof v;
        memcpy(p + i, &v, n);
        i += n;
    }
}

const char *esp_err_to_name(esp_err_t code) {
    switch (code) {
        case ESP_OK:                     return "ESP_OK";
        case ESP_FAIL:                   return "ESP_FAIL";
        case ESP_ERR_NO_MEM:             return "ESP_ERR_NO_MEM";
        case ESP_ERR_INVALID_ARG:        return "ESP_ERR_INVALID_ARG";
        case ESP_ERR_INVALID_STATE:      return "ESP_ERR_INVALID_STATE";
        case ESP_ERR_INVALID_SIZE:       return "ESP_ERR_INVALID_SIZE";
        case ESP_ERR_NOT_FOUND:          return "ESP_ERR_NOT_FOUND";
        case ESP_ERR_NOT_SUPPORTED:      return "ESP_ERR_NOT_SUPPORTED";
        case ESP_ERR_TIMEOUT:            return "ESP_ERR_TIMEOUT";
        case ESP_ERR_NVS_NOT_FOUND:      return "ESP_ERR_NVS_NOT_FOUND";
        case ESP_ERR_NVS_INVALID_LENGTH: return "ESP_ERR_NVS_INVALID_LENGTH";
        default:                         return "ESP_ERR";
    }
}

void esp_chip_info(esp_chip_info_t *out) {
    if (!out) return;
    out->model    = 0;
    out->features = CHIP_FEATURE_WIFI_BGN;
    out->revision = 0;
    out->cores    = 1;
}

void  *heap_caps_malloc(size_t size, uint32_t caps)            { (void)caps; return malloc(size); }
void  *heap_caps_calloc(size_t n, size_t size, uint32_t caps)  { (void)caps; return calloc(n, size); }
void   heap_caps_free(void *p)                                 { free(p); }
size_t heap_caps_get_free_size(uint32_t caps)                  { (void)caps; return 16u * 1024 * 1024; }
size_t heap_caps_get_largest_free_block(uint32_t caps)         { (void)caps; return 8u * 1024 * 1024; }
