# AI_wiresheet: the AI panel and the board points it builds with (16 UI, 8 AO, 8 DO).
include("${CMAKE_CURRENT_LIST_DIR}/../ai_wiresheet.cmake")
set(ui_assets index.html app.js route.js dashboard.js style.css ide.js ai_sim.wasm favicon.ico)
if(AI_WIRESHEET)
    set(board_srcs "board_io_bench.c")
    list(APPEND ui_assets ai.js)
endif()

idf_component_register(
    SRCS "embedded_engine_main.c"
         "wifi_manager.c"
         "web_server.c"
         "console_cmds.c"
         "engine.c"
         "objects.c"
         "expr.c"
         "script.c"
         "web_api.c"
         "bacnet_bridge.c"
         "dash_store.c"
         "net_remote.c"
         "auth_store.c"
         ${board_srcs}
    INCLUDE_DIRS "."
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
        json
        bacnet
        lwip
        mdns
        esp_websocket_client
)

# The web page is stored gzipped and sent that way (every browser unpacks it); this saves
# more than 100 KB of flash.
idf_build_get_property(python PYTHON)
foreach(asset ${ui_assets})
    set(gz "${CMAKE_CURRENT_BINARY_DIR}/${asset}.gz")
    add_custom_command(OUTPUT "${gz}"
        COMMAND ${python} "${CMAKE_CURRENT_SOURCE_DIR}/gzip_asset.py" "${CMAKE_CURRENT_SOURCE_DIR}/${asset}" "${gz}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${asset}" "${CMAKE_CURRENT_SOURCE_DIR}/gzip_asset.py"
        VERBATIM)
    target_add_binary_data(${COMPONENT_LIB} "${gz}" BINARY DEPENDS "${gz}")
endforeach()
