// board_io_bench.c - stand-in for the 16 UI / 8 AO / 8 DO hardware, which is still to be
// designed. Terminal readings are typed in on the wiresheet (POST /api/board); outputs go
// nowhere. A universal input reads as faulted until it has been given a value, so a
// program can never mistake a missing board for a good sensor. The hardware driver
// replaces this file behind the same board_io.h calls.
#include "board_io.h"

#include <math.h>

// One word per terminal, so the web task can write while the scan reads.
static volatile float s_ui[BOARD_UI_COUNT + 1];
static volatile bool  s_ui_set[BOARD_UI_COUNT + 1], s_contact[BOARD_UI_COUNT + 1];

bool board_ui_read(int ch, ui_sig_t sig, float *value) {
    float v = s_ui[ch];
    if (!s_ui_set[ch] || (sig == UI_SIG_4_20MA && v < 3.6f)) return false;   // below 3.6 mA = broken loop
    *value = v;
    return true;
}
bool board_ui_contact(int ch) { return s_contact[ch]; }
void board_ao_write(int ch, float percent) { (void)ch; (void)percent; }
void board_do_write(int ch, bool on)       { (void)ch; (void)on; }

bool board_bench_ui(int ch, float value) {               // NAN = sensor fault
    if (ch < 1 || ch > BOARD_UI_COUNT) return false;
    if (!isnan(value)) s_ui[ch] = value;
    s_ui_set[ch] = !isnan(value);
    return true;
}
bool board_bench_contact(int ch, bool closed) {
    if (ch < 1 || ch > BOARD_UI_COUNT) return false;
    s_contact[ch] = closed;
    return true;
}
