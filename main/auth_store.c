// auth_store.c - shared device/cluster bearer token, persisted in NVS.
#include "auth_store.h"

#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include "esp_log.h"

static const char *TAG = "auth";
static const char *NVS_NS  = "authcfg";
static const char *KEY_TOK = "token";

static char s_token[AUTH_TOKEN_MAXLEN + 1];
static SemaphoreHandle_t s_lock;

static void lock(void)   { if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY); }
static void unlock(void) { if (s_lock) xSemaphoreGive(s_lock); }

void auth_store_init(void)
{
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    s_token[0] = '\0';
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        char tmp[AUTH_TOKEN_MAXLEN + 1];
        size_t n = sizeof tmp;
        if (nvs_get_str(h, KEY_TOK, tmp, &n) == ESP_OK) strlcpy(s_token, tmp, sizeof s_token);
        nvs_close(h);
    }
    ESP_LOGI(TAG, "auth %s", s_token[0] ? "enabled (token set)" : "disabled (open until provisioned)");
}

bool auth_enabled(void)
{
    lock(); bool e = s_token[0] != '\0'; unlock(); return e;
}

size_t auth_get(char *out, size_t out_len)
{
    if (!out || out_len == 0) return 0;
    lock(); strlcpy(out, s_token, out_len); unlock();
    return strlen(out);
}

bool auth_match(const char *presented)
{
    lock();
    bool res;
    if (s_token[0] == '\0') {
        res = true;                         // auth disabled -> allow
    } else if (!presented) {
        res = false;
    } else {
        // length-checked, timing-flat compare
        size_t a = strlen(s_token), b = strlen(presented);
        size_t n = a < b ? a : b;
        volatile unsigned char diff = (a == b) ? 0 : 1;
        for (size_t i = 0; i < n; i++) diff |= (unsigned char)(s_token[i] ^ presented[i]);
        res = (diff == 0);
    }
    unlock();
    return res;
}

const char *auth_weak_reason(const char *token)
{
    if (!token || token[0] == '\0') return NULL;              // empty = clear (allowed)
    size_t len = strlen(token);
    if (len > AUTH_TOKEN_MAXLEN) return "too long (max 64 characters)";
    if (len < AUTH_TOKEN_MINLEN) return "too short (minimum 8 characters)";
    bool seen[256] = { false };
    int uniq = 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)token[i];
        if (!seen[c]) { seen[c] = true; uniq++; }
    }
    if (uniq < AUTH_TOKEN_MINUNIQ) return "too simple (needs at least 4 different characters)";
    return NULL;
}

esp_err_t auth_set(const char *token)
{
    if (!token) token = "";
    // Refuse trivially weak non-empty tokens (defence in depth; callers pre-check too).
    if (token[0] != '\0' && auth_weak_reason(token) != NULL) return ESP_ERR_INVALID_ARG;
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = nvs_set_str(h, KEY_TOK, token);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err == ESP_OK) { lock(); strlcpy(s_token, token, sizeof s_token); unlock(); }
    return err;
}

esp_err_t auth_clear(void)
{
    return auth_set("");
}
