// board_io.h - board-point I/O interface: 16 universal inputs, 8 analog outputs,
// 8 digital outputs.
//
// Compiled in when ESP_ENGINE_BOARD_IO is defined: by default on the ESP32-S3, on other
// chips with `idf.py -DAI_WIRESHEET=ON build`. Until the board exists, board_io_bench.c
// implements it with typed-in readings; the hardware driver (input mux + ADC, external
// DAC, latched DO) will implement the same calls later.
//
// Contract for the hardware driver: these run inside the scan, so they must only touch
// a cached image that a background task keeps fresh. They must never wait on a bus.
#pragma once

#include <stdbool.h>

#define BOARD_UI_COUNT 16
#define BOARD_AO_COUNT 8
#define BOARD_DO_COUNT 8

// UniversalInput `sigType` values.
typedef enum {
    UI_SIG_10K_T2 = 0,   // 10k type 2 thermistor -> degC
    UI_SIG_10K_T3 = 1,   // 10k type 3 thermistor -> degC
    UI_SIG_PT1000 = 2,   // PT1000 RTD            -> degC
    UI_SIG_0_10V  = 3,   // volts, scaled by the object
    UI_SIG_4_20MA = 4,   // milliamps, scaled by the object
    UI_SIG_COUNT
} ui_sig_t;

// Channels are 1-based, as printed on the terminals (UI1..UI16, AO1..AO8, DO1..DO8).
// Latest reading in the signal's own unit (degC, V or mA). Returns false on a sensor
// fault (open, short, out of range) or when no valid reading exists yet.
bool board_ui_read(int ch, ui_sig_t sig, float *value);
bool board_ui_contact(int ch);               // true = contact closed
void board_ao_write(int ch, float percent);  // 0..100
void board_do_write(int ch, bool on);

// Bench stand-in only (board_io_bench.c): set what a terminal reads. False = no such UI.
bool board_bench_ui(int ch, float value);    // NAN = sensor fault
bool board_bench_contact(int ch, bool closed);
