# ESP_Engine - ESP32-S3 Niagara-style control engine with a web wiresheet.
# Base scaffold: Wi-Fi STA, HTTP server, UART console, NVS persistence.
cmake_minimum_required(VERSION 3.16)
# The image carries its version, so that the web flasher can tell what is on a board
file(STRINGS main/engine.h PROJECT_VER REGEX "^#define ESP_ENGINE_VERSION ")
string(REGEX REPLACE ".*\"(.*)\".*" "\\1" PROJECT_VER "${PROJECT_VER}")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(ESP_Engine)

idf_build_get_property(chip IDF_TARGET)
if(NOT chip STREQUAL "esp32s3")
    message(FATAL_ERROR "ESP_Engine 2.0.0 and later run on the ESP32-S3 only, not on ${chip}. "
        "Run `idf.py set-target esp32s3`, or use release v1.8.3 for the ESP32-C6 and ESP32-WROOM.")
endif()
