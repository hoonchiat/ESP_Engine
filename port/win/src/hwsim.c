// hwsim.c - simulated GPIO / ADC / RMT (WS2812) / DAC for the Windows port.
// No real hardware: GPIO levels live in a RAM table, ADC reads return a settable
// simulated raw count, LED/DAC writes are recorded but otherwise inert.
#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"
#include "driver/gpio.h"
#include "esp_adc/adc_oneshot.h"
#include "driver/rmt_tx.h"
#include "driver/rmt_encoder.h"
#include "driver/dac_oneshot.h"

// ---- GPIO ----------------------------------------------------------------
#define SIM_PINS 64
static int s_level[SIM_PINS];   // simulated input/output levels

esp_err_t gpio_config(const gpio_config_t *cfg) { (void)cfg; return ESP_OK; }
esp_err_t gpio_reset_pin(gpio_num_t pin) { (void)pin; return ESP_OK; }

esp_err_t gpio_set_level(gpio_num_t pin, uint32_t level) {
    if (pin >= 0 && pin < SIM_PINS) s_level[pin] = level ? 1 : 0;
    return ESP_OK;
}
int gpio_get_level(gpio_num_t pin) {
    return (pin >= 0 && pin < SIM_PINS) ? s_level[pin] : 0;
}

// Test hook: force a simulated input pin level (declared in hwsim.h).
void hwsim_set_pin(int pin, int level) {
    if (pin >= 0 && pin < SIM_PINS) s_level[pin] = level ? 1 : 0;
}

// ---- ADC (oneshot) -------------------------------------------------------
static int s_adc_unit_dummy;
static int s_adc_raw[16];        // per-channel simulated raw (0..4095), default 0

esp_err_t adc_oneshot_new_unit(const adc_oneshot_unit_init_cfg_t *cfg, adc_oneshot_unit_handle_t *out) {
    (void)cfg;
    *out = (adc_oneshot_unit_handle_t)&s_adc_unit_dummy;
    return ESP_OK;
}
esp_err_t adc_oneshot_config_channel(adc_oneshot_unit_handle_t h, adc_channel_t ch, const adc_oneshot_chan_cfg_t *cfg) {
    (void)h; (void)ch; (void)cfg; return ESP_OK;
}
esp_err_t adc_oneshot_read(adc_oneshot_unit_handle_t h, adc_channel_t ch, int *out_raw) {
    (void)h;
    if (out_raw) *out_raw = (ch >= 0 && ch < 16) ? s_adc_raw[ch] : 0;
    return ESP_OK;
}
esp_err_t adc_oneshot_del_unit(adc_oneshot_unit_handle_t h) { (void)h; return ESP_OK; }

void hwsim_set_adc_raw(int ch, int raw) {
    if (ch >= 0 && ch < 16) s_adc_raw[ch] = raw;
}

// ---- RMT (WS2812 LED) ----------------------------------------------------
static int s_rmt_chan_dummy, s_rmt_enc_dummy;

esp_err_t rmt_new_tx_channel(const rmt_tx_channel_config_t *cfg, rmt_channel_handle_t *out) {
    (void)cfg; *out = (rmt_channel_handle_t)&s_rmt_chan_dummy; return ESP_OK;
}
esp_err_t rmt_del_channel(rmt_channel_handle_t ch) { (void)ch; return ESP_OK; }
esp_err_t rmt_enable(rmt_channel_handle_t ch) { (void)ch; return ESP_OK; }
esp_err_t rmt_disable(rmt_channel_handle_t ch) { (void)ch; return ESP_OK; }
esp_err_t rmt_transmit(rmt_channel_handle_t ch, rmt_encoder_handle_t enc,
                       const void *payload, size_t payload_bytes, const rmt_transmit_config_t *cfg) {
    (void)ch; (void)enc; (void)payload; (void)payload_bytes; (void)cfg; return ESP_OK;
}
esp_err_t rmt_tx_wait_all_done(rmt_channel_handle_t ch, int timeout_ms) { (void)ch; (void)timeout_ms; return ESP_OK; }
esp_err_t rmt_new_bytes_encoder(const rmt_bytes_encoder_config_t *cfg, rmt_encoder_handle_t *out) {
    (void)cfg; *out = (rmt_encoder_handle_t)&s_rmt_enc_dummy; return ESP_OK;
}
esp_err_t rmt_del_encoder(rmt_encoder_handle_t enc) { (void)enc; return ESP_OK; }

// ---- DAC (unused unless SOC_DAC_SUPPORTED) -------------------------------
static int s_dac_dummy;
esp_err_t dac_oneshot_new_channel(const dac_oneshot_config_t *cfg, dac_oneshot_handle_t *out) {
    (void)cfg; *out = (dac_oneshot_handle_t)&s_dac_dummy; return ESP_OK;
}
esp_err_t dac_oneshot_del_channel(dac_oneshot_handle_t h) { (void)h; return ESP_OK; }
esp_err_t dac_oneshot_output_voltage(dac_oneshot_handle_t h, uint8_t value) { (void)h; (void)value; return ESP_OK; }
