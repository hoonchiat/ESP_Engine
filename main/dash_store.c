// dash_store.c - NVS blob persistence for the dashboard layout.
// Mirrors the program blob helpers in engine.c, but its own namespace/key so it
// is independent of the control program.
#include "dash_store.h"

#include <stdlib.h>

#include "nvs.h"

static const char *NVS_NS  = "dash";
static const char *NVS_KEY = "layout";

esp_err_t dash_save(const char *json, size_t len) {
    nvs_handle_t h;
    esp_err_t e = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (e != ESP_OK) return e;
    e = nvs_set_blob(h, NVS_KEY, json, len);
    if (e == ESP_OK) e = nvs_commit(h);
    nvs_close(h);
    return e;
}

esp_err_t dash_load(char **out, size_t *out_len) {
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return ESP_FAIL;
    size_t sz = 0;
    if (nvs_get_blob(h, NVS_KEY, NULL, &sz) != ESP_OK || sz == 0) { nvs_close(h); return ESP_FAIL; }
    char *buf = malloc(sz + 1);
    if (!buf) { nvs_close(h); return ESP_ERR_NO_MEM; }
    esp_err_t e = nvs_get_blob(h, NVS_KEY, buf, &sz);
    nvs_close(h);
    if (e != ESP_OK) { free(buf); return e; }
    buf[sz] = '\0';
    *out = buf; *out_len = sz;
    return ESP_OK;
}
