// wifi_manager.h - Wi-Fi station control with NVS-persisted credentials.
#pragma once

#include <stddef.h>
#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define WIFI_SSID_MAXLEN 32   // 802.11 SSID max
#define WIFI_PASS_MAXLEN 64   // WPA2 passphrase max

// Bring up netif / event loop / Wi-Fi driver in station mode. Does not connect.
void wifi_manager_init(void);

// Persist credentials to NVS. pass may be NULL or "" for an open network.
esp_err_t wifi_manager_set_credentials(const char *ssid, const char *pass);

// Load credentials from NVS. Buffers are always NUL-terminated.
// Returns ESP_ERR_NVS_NOT_FOUND (or similar) when none are stored.
esp_err_t wifi_manager_get_credentials(char *ssid, size_t ssid_len,
                                       char *pass, size_t pass_len);

// Wipe stored credentials.
esp_err_t wifi_manager_erase_credentials(void);

// True if a non-empty SSID is stored in NVS.
bool wifi_manager_has_credentials(void);

// Load stored credentials and (re)connect. Auto-retries on drop.
esp_err_t wifi_manager_connect(void);

// Stop connecting / disconnect.
void wifi_manager_disconnect(void);

// True once an IP has been obtained.
bool wifi_manager_is_connected(void);

// Copy current IPv4 address as text ("0.0.0.0" when not connected).
void wifi_manager_get_ip(char *buf, size_t len);

#ifdef __cplusplus
}
#endif
