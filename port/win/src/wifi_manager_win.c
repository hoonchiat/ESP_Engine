// wifi_manager_win.c - Wi-Fi manager stub for the soft-controller. There is no
// radio; the server binds loopback. Only the three accessors web_server.c's
// /api/status handler needs are provided (Phase 4/5 can surface the real host IP).
#include <string.h>
#include "wifi_manager.h"

esp_err_t wifi_manager_get_credentials(char *ssid, size_t ssid_len, char *pass, size_t pass_len) {
    if (ssid && ssid_len) ssid[0] = 0;
    if (pass && pass_len) pass[0] = 0;
    return ESP_OK;
}
bool wifi_manager_is_connected(void) { return true; }   // soft-controller network is always "up"
void wifi_manager_get_ip(char *buf, size_t len) {
    if (buf && len) { strncpy(buf, "127.0.0.1", len - 1); buf[len - 1] = 0; }
}
