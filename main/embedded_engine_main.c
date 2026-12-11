// embedded_engine - ESP32-C6 Wi-Fi web server.
//
// Credentials are set over the serial console and persisted in NVS:
//   wifi_set <ssid> [password]   store credentials
//   wifi_connect                 connect now
//   wifi_status                  show link status
//   wifi_erase                   forget credentials
// On boot, stored credentials auto-connect; the status page is served at
// http://<device-ip>/.
#include <stdio.h>

#include "esp_log.h"
#include "esp_console.h"
#include "nvs_flash.h"

#include "wifi_manager.h"
#include "web_server.h"
#include "console_cmds.h"
#include "engine.h"
#include "bacnet_bridge.h"
#include "auth_store.h"

static const char *TAG = "engine";

static void init_nvs(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES ||
        ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);
}

static void start_console(void)
{
    esp_console_repl_t *repl = NULL;
    esp_console_repl_config_t repl_cfg = ESP_CONSOLE_REPL_CONFIG_DEFAULT();
    repl_cfg.prompt = "engine>";
    repl_cfg.max_cmdline_length = 1024;   // prog_load takes a full JSON program

    esp_console_dev_uart_config_t uart_cfg = ESP_CONSOLE_DEV_UART_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_console_new_repl_uart(&uart_cfg, &repl_cfg, &repl));

    esp_console_register_help_command();
    console_register_commands();

    ESP_ERROR_CHECK(esp_console_start_repl(repl));
}

void app_main(void)
{
    init_nvs();
    auth_store_init();   // load the shared bearer token (writes are open until one is set)
    wifi_manager_init();
    ESP_ERROR_CHECK(web_server_start());
    bacnet_bridge_init();   // BACnet object store + manager task (server off until enabled)
    engine_init();   // load saved program (if any) and start the scan task

    if (wifi_manager_has_credentials()) {
        ESP_LOGI(TAG, "stored credentials found - connecting");
        wifi_manager_connect();
    } else {
        ESP_LOGW(TAG, "no Wi-Fi credentials stored");
        ESP_LOGW(TAG, "set them on the console: wifi_set <ssid> [password]");
    }

    start_console();

    ESP_LOGI(TAG, "ready - type 'help' on the console for commands");
}
