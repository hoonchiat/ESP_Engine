// dash_store.h - persistence for the browser dashboard layout.
//
// The dashboard is a pure UI concern: widgets bind to wiresheet object slots,
// read live values over /ws, and write via /api/slot. The firmware does NOT
// interpret the dashboard - it only stores and serves an opaque JSON blob so the
// layout survives reboot and every browser sees the same dashboard.
#pragma once

#include <stddef.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Persist the dashboard JSON blob to NVS (overwrites any previous layout).
esp_err_t dash_save(const char *json, size_t len);

// Load the stored dashboard JSON. On ESP_OK, *out is a malloc'd NUL-terminated
// string the caller must free, and *out_len is its length. ESP_FAIL if none.
esp_err_t dash_load(char **out, size_t *out_len);

#ifdef __cplusplus
}
#endif
