// nvs_flash.h shim - init/erase of the file-backed NVS store.
#pragma once

#include "esp_err.h"

esp_err_t nvs_flash_init(void);
esp_err_t nvs_flash_erase(void);
