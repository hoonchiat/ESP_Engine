// driver/dac_oneshot.h shim - no DAC on the "windows" target (SOC_DAC_SUPPORTED
// is left undefined, so objects.c compiles the no-DAC path). Types provided so the
// unconditional #include resolves; impls in src/hwsim.c are harmless if unused.
#pragma once

#include <stdint.h>
#include "esp_err.h"

typedef struct dac_oneshot_ctx *dac_oneshot_handle_t;
typedef enum { DAC_CHAN_0 = 0, DAC_CHAN_1 = 1 } dac_channel_t;

typedef struct {
    dac_channel_t chan_id;
} dac_oneshot_config_t;

esp_err_t dac_oneshot_new_channel(const dac_oneshot_config_t *config, dac_oneshot_handle_t *ret_handle);
esp_err_t dac_oneshot_del_channel(dac_oneshot_handle_t handle);
esp_err_t dac_oneshot_output_voltage(dac_oneshot_handle_t handle, uint8_t value);
