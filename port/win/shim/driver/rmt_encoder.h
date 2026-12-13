// driver/rmt_encoder.h shim - WS2812 byte-encoder is a no-op (src/hwsim.c).
#pragma once

#include <stdint.h>
#include "esp_err.h"

typedef struct rmt_encoder_ctx *rmt_encoder_handle_t;

// Real IDF packs these as a 32-bit bitfield; plain fields are enough to compile
// the designated initializers in objects.c (values are never transmitted here).
typedef struct {
    uint16_t duration0;
    uint16_t level0;
    uint16_t duration1;
    uint16_t level1;
} rmt_symbol_word_t;

typedef struct {
    rmt_symbol_word_t bit0;
    rmt_symbol_word_t bit1;
    struct {
        uint32_t msb_first : 1;
    } flags;
} rmt_bytes_encoder_config_t;

esp_err_t rmt_new_bytes_encoder(const rmt_bytes_encoder_config_t *config, rmt_encoder_handle_t *ret_encoder);
esp_err_t rmt_del_encoder(rmt_encoder_handle_t encoder);
