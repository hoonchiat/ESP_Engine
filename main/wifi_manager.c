// wifi_manager.c - Wi-Fi STA + NVS-persisted credentials.
#include "wifi_manager.h"

#include <stdio.h>
#include <string.h>

#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "mdns.h"
#include "engine.h"   // ESP_ENGINE_VERSION (mDNS TXT)

static const char *TAG = "wifi_mgr";
static const char *NVS_NS = "wifi_cfg";
static const char *KEY_SSID = "ssid";
static const char *KEY_PASS = "pass";
static const char *KEY_HOST = "host";

#define WIFI_MAX_RETRY 5

static esp_netif_t *s_sta_netif = NULL;
static bool s_connected = false;        // got an IP
static bool s_want_connect = false;     // user asked to stay connected
static int  s_retry = 0;
static char s_ip[16] = "0.0.0.0";
static bool s_mdns_up = false;

// ---------------------------------------------------------------------------
// Event handling
// ---------------------------------------------------------------------------
static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        ESP_LOGI(TAG, "station started");
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *d = (wifi_event_sta_disconnected_t *)data;
        int reason = d ? d->reason : -1;
        s_connected = false;
        strcpy(s_ip, "0.0.0.0");
        if (s_want_connect && s_retry < WIFI_MAX_RETRY) {
            s_retry++;
            ESP_LOGW(TAG, "disconnected (reason %d), retry %d/%d",
                     reason, s_retry, WIFI_MAX_RETRY);
            esp_wifi_connect();
        } else if (s_want_connect) {
            ESP_LOGE(TAG, "connect failed after %d retries (last reason %d); "
                     "check credentials", WIFI_MAX_RETRY, reason);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = (ip_event_got_ip_t *)data;
        snprintf(s_ip, sizeof(s_ip), IPSTR, IP2STR(&e->ip_info.ip));
        s_connected = true;
        s_retry = 0;
        ESP_LOGI(TAG, "connected, ip=%s", s_ip);
    }
}

// ---------------------------------------------------------------------------
// Hostname (mDNS + DHCP)
// ---------------------------------------------------------------------------
esp_err_t wifi_manager_get_hostname(char *host, size_t host_len)
{
    if (!host || host_len == 0) return ESP_ERR_INVALID_ARG;
    strlcpy(host, WIFI_HOST_DEFAULT, host_len);          // default unless NVS overrides
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return ESP_OK;
    char tmp[WIFI_HOST_MAXLEN + 1];
    size_t tlen = sizeof tmp;
    if (nvs_get_str(h, KEY_HOST, tmp, &tlen) == ESP_OK && tmp[0] != '\0')
        strlcpy(host, tmp, host_len);
    nvs_close(h);
    return ESP_OK;
}

static bool host_valid(const char *s)
{
    if (s == NULL || s[0] == '\0') return false;
    size_t n = strlen(s);
    if (n > WIFI_HOST_MAXLEN) return false;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '-' || c == '_';
        if (!ok) return false;
    }
    return s[0] != '-' && s[n - 1] != '-';               // no leading/trailing hyphen
}

esp_err_t wifi_manager_set_hostname(const char *host)
{
    if (!host_valid(host)) return ESP_ERR_INVALID_ARG;
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = nvs_set_str(h, KEY_HOST, host);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err != ESP_OK) return err;
    if (s_sta_netif) esp_netif_set_hostname(s_sta_netif, host);   // DHCP (next renew)
    if (s_mdns_up)   mdns_hostname_set(host);                     // mDNS (immediate)
    ESP_LOGI(TAG, "hostname set to %s.local", host);
    return ESP_OK;
}

static void start_mdns(void)
{
    char host[WIFI_HOST_MAXLEN + 1];
    wifi_manager_get_hostname(host, sizeof host);
    if (s_sta_netif) esp_netif_set_hostname(s_sta_netif, host);
    esp_err_t e = mdns_init();
    if (e != ESP_OK) { ESP_LOGW(TAG, "mdns_init failed: %s", esp_err_to_name(e)); return; }
    s_mdns_up = true;
    mdns_hostname_set(host);
    mdns_instance_name_set("ESP_Engine");
    mdns_service_add(NULL, "_http", "_tcp", 80, NULL, 0);        // advertise the web UI
    // Dedicated service so ESP_Engine units can discover each other (v1.6.0
    // network data sharing). TXT carries a friendly name, chip and firmware ver.
    mdns_txt_item_t txt[] = {
        { "name", host },
        { "chip", CONFIG_IDF_TARGET },
        { "ver",  ESP_ENGINE_VERSION },
    };
    mdns_service_add(NULL, "_espengine", "_tcp", 80, txt, sizeof txt / sizeof txt[0]);
    ESP_LOGI(TAG, "mDNS up: http://%s.local", host);
}

// ---------------------------------------------------------------------------
// Init
// ---------------------------------------------------------------------------
void wifi_manager_init(void)
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    s_sta_netif = esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, &on_event, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, &on_event, NULL, NULL));

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    // We own the credential store (NVS namespace "wifi_cfg"), so keep the
    // driver's own copy in RAM only.
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_start());

    // Mains-powered controller: disable Wi-Fi modem sleep. Default power save
    // batches downlink to the DTIM beacon, which delays TCP ACKs and makes the
    // /ws live stream stutter and the web UI feel frozen. NONE keeps latency low
    // (also steadier for BACnet/IP UDP).
    esp_wifi_set_ps(WIFI_PS_NONE);

    // mDNS responder so the controller is reachable at <hostname>.local
    // (default esp32.local). The hostname persists in NVS and can be changed
    // with the console `config` command.
    start_mdns();
}

// ---------------------------------------------------------------------------
// NVS credential storage
// ---------------------------------------------------------------------------
esp_err_t wifi_manager_set_credentials(const char *ssid, const char *pass)
{
    if (ssid == NULL || ssid[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_str(h, KEY_SSID, ssid);
    if (err == ESP_OK) {
        err = nvs_set_str(h, KEY_PASS, pass ? pass : "");
    }
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

esp_err_t wifi_manager_get_credentials(char *ssid, size_t ssid_len,
                                       char *pass, size_t pass_len)
{
    if (ssid_len) ssid[0] = '\0';
    if (pass_len) pass[0] = '\0';

    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READONLY, &h);
    if (err != ESP_OK) {
        return err;  // ESP_ERR_NVS_NOT_FOUND when namespace never written
    }
    size_t len = ssid_len;
    err = nvs_get_str(h, KEY_SSID, ssid, &len);
    if (err == ESP_OK) {
        len = pass_len;
        esp_err_t perr = nvs_get_str(h, KEY_PASS, pass, &len);
        if (perr == ESP_ERR_NVS_NOT_FOUND) {
            if (pass_len) pass[0] = '\0';  // open network stored without password
        } else if (perr != ESP_OK) {
            err = perr;
        }
    }
    nvs_close(h);
    return err;
}

esp_err_t wifi_manager_erase_credentials(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_erase_all(h);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

bool wifi_manager_has_credentials(void)
{
    char ssid[WIFI_SSID_MAXLEN + 1];
    char pass[WIFI_PASS_MAXLEN + 1];
    return wifi_manager_get_credentials(ssid, sizeof(ssid),
                                        pass, sizeof(pass)) == ESP_OK
           && ssid[0] != '\0';
}

// ---------------------------------------------------------------------------
// Connect / disconnect
// ---------------------------------------------------------------------------
esp_err_t wifi_manager_connect(void)
{
    char ssid[WIFI_SSID_MAXLEN + 1];
    char pass[WIFI_PASS_MAXLEN + 1];
    esp_err_t err = wifi_manager_get_credentials(ssid, sizeof(ssid),
                                                 pass, sizeof(pass));
    if (err != ESP_OK) {
        return err;
    }
    if (ssid[0] == '\0') {
        return ESP_ERR_NOT_FOUND;
    }

    wifi_config_t wc = {0};
    strlcpy((char *)wc.sta.ssid, ssid, sizeof(wc.sta.ssid));
    strlcpy((char *)wc.sta.password, pass, sizeof(wc.sta.password));
    // Leave auth threshold at OPEN so both open and secured APs are allowed.
    // WPA3-SAE compatibility: offer BOTH PWE derivation methods
    // (hunt-and-peck + hash-to-element). A zeroed config leaves this at
    // UNSPECIFIED, which on the ESP32-classic stack means hunt-and-peck only,
    // so it stalls in the auth phase against WPA3 / WPA2+WPA3-mixed APs that
    // require H2E. The newer C6 stack negotiates H2E by default -- that is why
    // the C6 connects on these same credentials and the WROOM did not.
    wc.sta.pmf_cfg.capable = true;
    wc.sta.pmf_cfg.required = false;
    wc.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    // Mesh / multi-AP networks (e.g. "pjoshua2.4" advertises 3 BSSIDs) need a
    // full all-channel scan plus "connect to the strongest" so the station
    // associates with the nearest node. The default WIFI_FAST_SCAN grabs the
    // first matching BSSID in scan order, which can be a distant mesh node
    // whose link is too marginal to complete auth (reason 2 = AUTH_EXPIRE).
    wc.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    wc.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;

    // Cancel any attempt already in flight before reconfiguring: calling this
    // while the station is mid-connect makes esp_wifi_set_config() return
    // ESP_ERR_WIFI_STATE. Clear s_want_connect first so the resulting
    // STA_DISCONNECTED event does not auto-retry the stale config, and return
    // the error instead of ESP_ERROR_CHECK()-aborting (which rebooted the board).
    s_want_connect = false;
    esp_wifi_disconnect();

    esp_err_t cerr = esp_wifi_set_config(WIFI_IF_STA, &wc);
    if (cerr != ESP_OK) {
        ESP_LOGE(TAG, "set_config failed: %s", esp_err_to_name(cerr));
        return cerr;
    }

    s_want_connect = true;
    s_retry = 0;
    return esp_wifi_connect();
}

void wifi_manager_disconnect(void)
{
    s_want_connect = false;
    s_connected = false;
    strcpy(s_ip, "0.0.0.0");
    esp_wifi_disconnect();
}

bool wifi_manager_is_connected(void)
{
    return s_connected;
}

void wifi_manager_get_ip(char *buf, size_t len)
{
    strlcpy(buf, s_ip, len);
}
