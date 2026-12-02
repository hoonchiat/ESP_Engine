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

static const char *TAG = "wifi_mgr";
static const char *NVS_NS = "wifi_cfg";
static const char *KEY_SSID = "ssid";
static const char *KEY_PASS = "pass";

#define WIFI_MAX_RETRY 5

static esp_netif_t *s_sta_netif = NULL;
static bool s_connected = false;        // got an IP
static bool s_want_connect = false;     // user asked to stay connected
static int  s_retry = 0;
static char s_ip[16] = "0.0.0.0";

// ---------------------------------------------------------------------------
// Event handling
// ---------------------------------------------------------------------------
static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        ESP_LOGI(TAG, "station started");
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        s_connected = false;
        strcpy(s_ip, "0.0.0.0");
        if (s_want_connect && s_retry < WIFI_MAX_RETRY) {
            s_retry++;
            ESP_LOGW(TAG, "disconnected, retry %d/%d", s_retry, WIFI_MAX_RETRY);
            esp_wifi_connect();
        } else if (s_want_connect) {
            ESP_LOGE(TAG, "connect failed after %d retries; check credentials",
                     WIFI_MAX_RETRY);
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
            pass[0] = '\0';  // open network stored without password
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
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wc));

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
