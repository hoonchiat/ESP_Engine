// esp_system.h shim - restart, heap totals, RNG.
#pragma once

#include <stdint.h>
#include <stddef.h>

void     esp_restart(void);                 // exit the process (soft-controller)
uint32_t esp_get_free_heap_size(void);      // process working set (approx)
uint32_t esp_get_minimum_free_heap_size(void);
uint32_t esp_random(void);                  // CSPRNG via the OS
void     esp_fill_random(void *buf, size_t len);
