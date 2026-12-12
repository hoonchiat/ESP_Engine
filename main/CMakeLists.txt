idf_component_register(
    SRCS "embedded_engine_main.c"
         "wifi_manager.c"
         "web_server.c"
         "console_cmds.c"
         "engine.c"
         "objects.c"
         "expr.c"
         "web_api.c"
         "bacnet_bridge.c"
         "dash_store.c"
         "net_remote.c"
         "auth_store.c"
    INCLUDE_DIRS "."
    EMBED_TXTFILES "index.html" "app.js" "dashboard.js" "style.css"
    PRIV_REQUIRES
        nvs_flash
        esp_wifi
        esp_netif
        esp_event
        esp_http_server
        esp_http_client
        esp_timer
        console
        esp_driver_uart
        esp_adc
        esp_driver_gpio
        esp_driver_rmt
        esp_driver_dac
        json
        bacnet
        lwip
        mdns
        esp_websocket_client
)
