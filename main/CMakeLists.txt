idf_component_register(
    SRCS "embedded_engine_main.c"
         "wifi_manager.c"
         "web_server.c"
         "console_cmds.c"
         "engine.c"
         "objects.c"
    INCLUDE_DIRS "."
    EMBED_TXTFILES "index.html"
    PRIV_REQUIRES
        nvs_flash
        esp_wifi
        esp_netif
        esp_event
        esp_http_server
        esp_timer
        console
        esp_driver_uart
        esp_adc
        esp_driver_gpio
        esp_driver_rmt
        json
)
