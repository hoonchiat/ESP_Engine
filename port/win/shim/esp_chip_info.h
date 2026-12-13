// esp_chip_info.h shim - reports a synthetic "windows" chip.
#pragma once

#include <stdint.h>

typedef enum {
    CHIP_FEATURE_EMB_FLASH = 1 << 0,
    CHIP_FEATURE_WIFI_BGN  = 1 << 1,
    CHIP_FEATURE_BLE       = 1 << 4,
    CHIP_FEATURE_BT        = 1 << 5,
} esp_chip_feature_t;

typedef struct {
    uint32_t model;
    uint32_t features;
    uint16_t revision;
    uint8_t  cores;
} esp_chip_info_t;

void esp_chip_info(esp_chip_info_t *out);
