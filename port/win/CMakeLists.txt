# ESP_Engine - native Windows build (soft-controller).
#
# Toolchain: MinGW-w64 GCC (installed under the user profile via scoop, no admin).
#     cmake -S port/win -B build-win -G Ninja -DCMAKE_C_COMPILER=gcc
#     ninja -C build-win
# (MSVC/cl is also supported if ever present; the flags below branch on the compiler.)
#
# Phase 1 (now): a smoke target that builds the portable expression evaluator
# natively to validate the MSVC toolchain. The full soft-controller executable
# (engine + web UI + BACnet/IP via the shim layer) is added in later phases.
cmake_minimum_required(VERSION 3.20)
project(esp_engine_win C)
add_compile_definitions(CJSON_NESTING_LIMIT=16)   # as on the device

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

# Repo layout: this file is at <root>/port/win/.
get_filename_component(ENGINE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(MAIN_DIR "${ENGINE_ROOT}/main")

# --- Phase 1: toolchain smoke test -----------------------------------------
# expr.c is dependency-free portable C (stdio/stdint/string/math only), so it
# builds natively with no shims. If this compiles and the asserts pass, MSVC +
# our build invocation are good, and the portable core behaves identically to the
# device (IEEE-754 single precision on both).
add_executable(expr_smoke
    src/smoke_main.c
    "${MAIN_DIR}/expr.c"
)
target_include_directories(expr_smoke PRIVATE "${MAIN_DIR}")
if(MSVC)
    target_compile_options(expr_smoke PRIVATE /W3)
    target_compile_definitions(expr_smoke PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(expr_smoke PRIVATE -Wall -Wextra)
endif()

# --- Phase 2: headless engine ----------------------------------------------
# The control engine (scan loop, object evals, Formula VM, link resolution, NVS
# persistence) running natively on Windows via the shim layer. The web server,
# BACnet/IP and peer-net layers are not linked here; their call sites resolve to
# the no-op stubs in src/stubs_net.c (real Winsock versions land in Phase 3/4).
set(SHIM_DIR   "${CMAKE_CURRENT_SOURCE_DIR}/shim")
set(CJSON_DIR  "${CMAKE_CURRENT_SOURCE_DIR}/third_party/cjson")
set(BACNET_DIR "${ENGINE_ROOT}/components/bacnet")

add_executable(headless_engine
    src/headless_main.c
    src/os_win.c
    src/time_win.c
    src/sys_win.c
    src/nvs_win.c
    src/compat_win.c
    src/hwsim.c
    src/stubs_bacnet.c
    src/stubs_net.c
    "${MAIN_DIR}/engine.c"
    "${MAIN_DIR}/objects.c"
    "${MAIN_DIR}/expr.c"
    "${MAIN_DIR}/script.c"
    "${CJSON_DIR}/cJSON.c"
)
target_include_directories(headless_engine PRIVATE "${SHIM_DIR}" "${MAIN_DIR}" "${CJSON_DIR}")
target_link_libraries(headless_engine PRIVATE winmm)   # os_win.c raises the 1 ms timer resolution
# Force-include sdkconfig.h (target/feature macros) and port_compat.h (strlcpy/strlcat)
# into every translation unit, exactly as the standalone compiles did. The SHELL:
# prefix stops CMake from de-duplicating the repeated -include flag (which would
# otherwise drop the second one and feed its filename to gcc as an input).
target_compile_options(headless_engine PRIVATE
    "SHELL:-include sdkconfig.h" "SHELL:-include port_compat.h")
if(MSVC)
    target_compile_options(headless_engine PRIVATE /W3)
    target_compile_definitions(headless_engine PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(headless_engine PRIVATE -Wall)
endif()

# --- Phase 3 de-risk: HTTP/WebSocket backend smoke test --------------------
# Validates the esp_http_server shim (httpd_win.c) in isolation: serves a page,
# upgrades /ws, and pushes a counter via httpd_queue_work -> ws_send_frame_async.
add_executable(http_smoke
    src/http_smoke.c
    src/httpd_win.c
    src/os_win.c
    src/time_win.c
)
target_include_directories(http_smoke PRIVATE "${SHIM_DIR}" "${MAIN_DIR}")
target_compile_options(http_smoke PRIVATE
    "SHELL:-include sdkconfig.h" "SHELL:-include port_compat.h")
target_link_libraries(http_smoke PRIVATE ws2_32 winmm)
if(NOT MSVC)
    target_compile_options(http_smoke PRIVATE -Wall)
endif()

# --- Phase 4b de-risk: peer-net client shims --------------------------------
# Exercises the Winsock esp_http_client + esp_websocket_client shims against a
# running web_engine (127.0.0.1:8080), independent of net_remote's SSRF gate.
add_executable(net_client_smoke
    src/net_client_smoke.c
    src/net_clients_win.c
    src/sys_win.c
)
target_include_directories(net_client_smoke PRIVATE "${SHIM_DIR}")
target_link_libraries(net_client_smoke PRIVATE ws2_32)
if(NOT MSVC)
    target_compile_options(net_client_smoke PRIVATE -Wall)
endif()

# --- Phase 3: full web soft-controller -------------------------------------
# Engine + browser wiresheet/dashboard over the hand-written HTTP/WS server.
# BACnet/IP and peer-net still resolve to the stubs (Phase 4); Wi-Fi is a stub.
# AI_wiresheet is on by default here too; -DAI_WIRESHEET=OFF leaves it out.
include("${ENGINE_ROOT}/ai_wiresheet.cmake")
if(AI_WIRESHEET)
    set(AI_SRCS src/assets_ai_win.c src/ai_relay_win.c "${MAIN_DIR}/board_io_bench.c")
endif()
add_executable(web_engine
    ${AI_SRCS}
    src/main_win.c
    src/os_win.c
    src/time_win.c
    src/sys_win.c
    src/nvs_win.c
    src/compat_win.c
    src/hwsim.c
    src/httpd_win.c
    src/assets_win.c
    src/net_shim.c
    src/net_clients_win.c
    src/wifi_manager_win.c
    "${MAIN_DIR}/engine.c"
    "${MAIN_DIR}/objects.c"
    "${MAIN_DIR}/expr.c"
    "${MAIN_DIR}/script.c"
    "${MAIN_DIR}/web_server.c"
    "${MAIN_DIR}/web_api.c"
    "${MAIN_DIR}/auth_store.c"
    "${MAIN_DIR}/dash_store.c"
    "${MAIN_DIR}/net_remote.c"
    "${MAIN_DIR}/bacnet_bridge.c"
    "${BACNET_DIR}/bacnet_apdu.c"
    "${BACNET_DIR}/bacnet_npdu.c"
    "${BACNET_DIR}/bacnet_bvlc.c"
    "${BACNET_DIR}/bacnet_tag.c"
    "${BACNET_DIR}/bacnet_objects.c"
    "${CJSON_DIR}/cJSON.c"
)
if(AI_WIRESHEET)
    target_compile_definitions(web_engine PRIVATE ESP_ENGINE_BOARD_IO ESP_ENGINE_AI_RELAY)
    target_include_directories(web_engine PRIVATE src)
    target_link_libraries(web_engine PRIVATE winhttp)
endif()
target_include_directories(web_engine PRIVATE "${SHIM_DIR}" "${MAIN_DIR}" "${CJSON_DIR}" "${BACNET_DIR}/include")
target_compile_options(web_engine PRIVATE
    "SHELL:-include sdkconfig.h" "SHELL:-include port_compat.h")
target_link_libraries(web_engine PRIVATE ws2_32 iphlpapi winmm)
if(MSVC)
    target_compile_options(web_engine PRIVATE /W3)
    target_compile_definitions(web_engine PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    # -Wno-pointer-sign: Winsock's send/recv take char* buffers where the ESP socket
    # code passes uint8_t* (lwIP uses void*). Benign, and the ESP sources are unedited.
    target_compile_options(web_engine PRIVATE -Wall -Wno-pointer-sign)
    target_link_options(web_engine PRIVATE -static)   # no MinGW DLLs needed on the PC
endif()
