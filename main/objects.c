// objects.c - object-type registry, evaluation, and HW binding.
#include "objects.h"
#include "bacnet_bridge.h"
#include "net_remote.h"
#include "expr.h"
#include "script.h"
#ifdef ESP_ENGINE_BOARD_IO
#include "board_io.h"
#endif

#include <math.h>
#include <string.h>
#include <stdlib.h>

#include "driver/gpio.h"
#include "esp_adc/adc_oneshot.h"
#include "driver/rmt_tx.h"
#include "driver/rmt_encoder.h"
#include "esp_log.h"

static const char *TAG = "objects";

// --------------------------------------------------------------------------
// Pin capability tables (ESP32-S3, conservative defaults)
// --------------------------------------------------------------------------
#if defined(ESP_ENGINE_HOST_PORT)
// Host soft-controller (Windows): all peripherals are simulated, so there is no
// physical pin map to honour. Accept the UNION of the valid pins of the ESP32-S3 and
// of the boards 1.x ran on (ESP32-C6, ESP32/WROOM), so a program or user-library group backed
// up from ANY chip restores and runs here unchanged -- the host is chip-agnostic.
static const int ADC_PINS[] = { 0,1,2,3,4,5,6,7,8,9,10, 32,33,34,35,36,37,38,39 };
static const int DIO_PINS[] = { 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,
                                25,26,27,32,33,38,39,40,41,42,47,48 };
#else
// ESP32-S3: ADC1_CHn = GPIO(n+1), i.e. channel == GPIO-1 (GPIO1-10). Avoid
// strapping (0,3,45,46), USB (19,20), SPI flash/PSRAM (26-37) and UART0
// console (43,44). GPIO0 is kept as a DIO (the BOOT button); GPIO48 is the
// common onboard WS2812.
static const int ADC_PINS[] = { 1,2,4,5,6,7,8,9,10 };
static const int DIO_PINS[] = { 0,1,2,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,21,38,39,40,41,42,47,48 };
#endif

const int *valid_adc_pins(int *n) { *n = (int)(sizeof(ADC_PINS)/sizeof(ADC_PINS[0])); return ADC_PINS; }
const int *valid_dio_pins(int *n) { *n = (int)(sizeof(DIO_PINS)/sizeof(DIO_PINS[0])); return DIO_PINS; }

bool pin_is_adc(int pin) {
    for (size_t i = 0; i < sizeof(ADC_PINS)/sizeof(ADC_PINS[0]); i++) if (ADC_PINS[i] == pin) return true;
    return false;
}
bool pin_is_dio(int pin) {
    for (size_t i = 0; i < sizeof(DIO_PINS)/sizeof(DIO_PINS[0]); i++) if (DIO_PINS[i] == pin) return true;
    return false;
}

// Map an ADC-capable GPIO to its ADC1 channel.
static int adc_channel_for(int pin) {
#if defined(ESP_ENGINE_HOST_PORT)
    return pin_is_adc(pin) ? pin : -1;   // simulated ADC; channel == GPIO (hwsim bounds-checks the index)
#else
    return pin_is_adc(pin) ? (pin - 1) : -1;   // S3: ADC1_CHn = GPIO(n+1)
#endif
}

static uint8_t clamp255(float f) { if (f < 0) f = 0; if (f > 255) f = 255; return (uint8_t)(f + 0.5f); }

// --------------------------------------------------------------------------
// Shared ADC oneshot unit (ADC1). See adc_channel_for for the pins.
// --------------------------------------------------------------------------
static adc_oneshot_unit_handle_t s_adc = NULL;
static void adc_ensure(void) {
    if (s_adc) return;
    adc_oneshot_unit_init_cfg_t u = { .unit_id = ADC_UNIT_1 };
    if (adc_oneshot_new_unit(&u, &s_adc) != ESP_OK) s_adc = NULL;
}

// --------------------------------------------------------------------------
// Commandable-object priority drive. An output/value object exposes three
// priority inputs (in1/in5/in16 at BACnet priorities 1, 5, 16), each paired
// with a boolean ENABLE gate (en1/en5/en16). A priority commands its value when
// it is "active"; otherwise it RELINQUISHES (writes NULL) so a lower engine
// priority -- or a BMS write at another level (e.g. operator priority 8), or the
// relinquish-default -- takes over.
//
//     active(P) = inP wired AND enP
//
// The enable is honoured whether it is wired (a live gate from logic) or left as
// a property literal; enP defaults to true, so wiring an input alone still
// commands, while setting enP=false RELEASES that priority -- something a plain
// value link can't express, since a boolean link only ever commands true/false,
// never null. An unwired input never commands (its literal would be a stuck 0).
// i*/e* are slot indices; in_driven (set each scan by the engine) says which are
// wired. Returns the effective value in *eff and the active priority (1..16, or
// 0 = relinquished to default) in *actprio.
// --------------------------------------------------------------------------
static bool prio_active(obj_inst_t *o, int i_in, int i_en) {
    // input must be wired AND the enable (wired value or property literal) true
    return (o->in_driven & (1u << i_in)) != 0 && o->slots[i_en].v.b;
}
static void bac_drive(obj_inst_t *o, bac_pt_t pt, int inst,
                      int i1, int i5, int i16, int e1, int e5, int e16,
                      float v1, float v5, float v16, float relq,
                      float *eff, int *actprio) {
    bacnet_relinquish_default(pt, inst, relq);
    bacnet_cmd(pt, inst, 1,  v1,  !prio_active(o, i1,  e1));
    bacnet_cmd(pt, inst, 5,  v5,  !prio_active(o, i5,  e5));
    bacnet_cmd(pt, inst, 16, v16, !prio_active(o, i16, e16));
    if (!bacnet_effective_pt(pt, inst, eff)) *eff = relq;
    *actprio = bacnet_active_priority(pt, inst);
}
// Same arbitration locally for an unmapped output (no BACnet instance): the
// highest (lowest-numbered) ACTIVE input wins; else the relinquish default.
static void local_drive(obj_inst_t *o, int i1, int i5, int i16, int e1, int e5, int e16,
                        float v1, float v5, float v16, float relq,
                        float *eff, int *actprio) {
    if      (prio_active(o, i1,  e1))  { *eff = v1;  *actprio = 1;  }
    else if (prio_active(o, i5,  e5))  { *eff = v5;  *actprio = 5;  }
    else if (prio_active(o, i16, e16)) { *eff = v16; *actprio = 16; }
    else                               { *eff = relq; *actprio = 0; }
}

// --------------------------------------------------------------------------
// eval functions (slot indices match the slot_def arrays below)
// --------------------------------------------------------------------------
static void ev_binin(obj_inst_t *o, float dt) { (void)dt;  // slots: pin,pull,invert,biInst,out
    int pin = whole(o->slots[0].v.f);
    bool level = (pin >= 0) ? (gpio_get_level(pin) != 0) : false;
    bool out = o->slots[2].v.b ? !level : level;           // invert for active-low wiring
    o->slots[4].v.b = out;
    int bi = whole(o->slots[3].v.f);
    if (bi >= 0) bacnet_pub_bi(bi, out);
}
static void ev_anain(obj_inst_t *o, float dt) { (void)dt;   // slots: pin,aiInst,out
    if (s_adc && o->hw_aux >= 0) {
        int raw = 0;
        if (adc_oneshot_read(s_adc, o->hw_aux, &raw) == ESP_OK) o->slots[2].v.f = (float)raw;
    }
    int ai = whole(o->slots[1].v.f);
    if (ai >= 0) bacnet_pub_ai(ai, o->slots[2].v.f);
}
// ---- Network data sharing (v1.6.0) ----
// RemoteInput: net_remote subscribes to the peer unit's /ws live stream in the
// background; eval just copies the cached value/reachability (keyed by this
// object's id) to out.
static void ev_remotein(obj_inst_t *o, float dt) { (void)dt;  // ip1..4,remId,remIdx,pollMs,out,online
    float v = 0; bool online = false;
    net_remote_read(o->id, &v, &online);
    o->slots[7].v.f = v;        // out
    o->slots[8].v.b = online;   // online
}
// RemoteOutput: publish this object's in/enable to the write table; the background
// task POSTs it to the peer. out slot reports the last write's reachability.
static void ev_remoteout(obj_inst_t *o, float dt) { (void)dt;  // ip1..4,remId,remIdx,writeMs,in,enable,online
    bool online = net_remote_set_write(o->id, o->slots[7].v.f, o->slots[8].v.b);
    o->slots[9].v.b = online;   // online
}
// Binary variants: same net_remote machinery (bool rides as 0/1), but the local
// out/in slot is BOOL so it links to boolean logic (links are strictly type-matched).
static void ev_remotein_b(obj_inst_t *o, float dt) { (void)dt;  // ..pollMs,out(BOOL),online
    float v = 0; bool online = false;
    net_remote_read(o->id, &v, &online);
    o->slots[7].v.b = (v != 0.0f);   // out (bool)
    o->slots[8].v.b = online;        // online
}
static void ev_remoteout_b(obj_inst_t *o, float dt) { (void)dt;  // ..writeMs,in(BOOL),enable,online
    bool online = net_remote_set_write(o->id, o->slots[7].v.b ? 1.0f : 0.0f, o->slots[8].v.b);
    o->slots[9].v.b = online;        // online
}
// ---- Math (two float inputs a,b -> float out; abs/neg take one input) ----
static void ev_add (obj_inst_t *o, float dt) { (void)dt; o->slots[2].v.f = o->slots[0].v.f + o->slots[1].v.f; }
static void ev_sub (obj_inst_t *o, float dt) { (void)dt; o->slots[2].v.f = o->slots[0].v.f - o->slots[1].v.f; }
static void ev_mul (obj_inst_t *o, float dt) { (void)dt; o->slots[2].v.f = o->slots[0].v.f * o->slots[1].v.f; }
static void ev_div (obj_inst_t *o, float dt) { (void)dt; float b=o->slots[1].v.f; o->slots[2].v.f = (b!=0.0f)?o->slots[0].v.f/b:0.0f; }
static void ev_min (obj_inst_t *o, float dt) { (void)dt; float a=o->slots[0].v.f,b=o->slots[1].v.f; o->slots[2].v.f=(a<b)?a:b; }
static void ev_max (obj_inst_t *o, float dt) { (void)dt; float a=o->slots[0].v.f,b=o->slots[1].v.f; o->slots[2].v.f=(a>b)?a:b; }
static void ev_avg (obj_inst_t *o, float dt) { (void)dt; o->slots[2].v.f = (o->slots[0].v.f + o->slots[1].v.f) * 0.5f; }
static void ev_abs (obj_inst_t *o, float dt) { (void)dt; float a=o->slots[0].v.f; o->slots[1].v.f=(a<0.0f)?-a:a; }
static void ev_neg (obj_inst_t *o, float dt) { (void)dt; o->slots[1].v.f = -o->slots[0].v.f; }
// ---- Compare (two float inputs a,b -> bool out) ----
static void ev_eq  (obj_inst_t *o, float dt) { (void)dt; o->slots[2].v.b = o->slots[0].v.f == o->slots[1].v.f; }
static void ev_neq (obj_inst_t *o, float dt) { (void)dt; o->slots[2].v.b = o->slots[0].v.f != o->slots[1].v.f; }
static void ev_gt  (obj_inst_t *o, float dt) { (void)dt; o->slots[2].v.b = o->slots[0].v.f >  o->slots[1].v.f; }
static void ev_gte (obj_inst_t *o, float dt) { (void)dt; o->slots[2].v.b = o->slots[0].v.f >= o->slots[1].v.f; }
static void ev_lt  (obj_inst_t *o, float dt) { (void)dt; o->slots[2].v.b = o->slots[0].v.f <  o->slots[1].v.f; }
static void ev_lte (obj_inst_t *o, float dt) { (void)dt; o->slots[2].v.b = o->slots[0].v.f <= o->slots[1].v.f; }
// ---- Logic (bool inputs -> bool out) ----
static void ev_and (obj_inst_t *o, float dt) { (void)dt; o->slots[2].v.b = o->slots[0].v.b && o->slots[1].v.b; }
static void ev_or  (obj_inst_t *o, float dt) { (void)dt; o->slots[2].v.b = o->slots[0].v.b || o->slots[1].v.b; }
static void ev_xor (obj_inst_t *o, float dt) { (void)dt; o->slots[2].v.b = o->slots[0].v.b ^  o->slots[1].v.b; }
static void ev_not (obj_inst_t *o, float dt) { (void)dt; o->slots[1].v.b = !o->slots[0].v.b; }

static void ev_pid(obj_inst_t *o, float dt) {
    float Kp=o->slots[0].v.f, Ki=o->slots[1].v.f, Kd=o->slots[2].v.f;
    float omin=o->slots[3].v.f, omax=o->slots[4].v.f;
    float sp=o->slots[5].v.f, pv=o->slots[6].v.f; bool en=o->slots[7].v.b;
    if (!en) { o->state[0]=0; o->state[1]=0; o->slots[8].v.f=0; return; }
    if (dt <= 0) dt = 0.001f;
    float err  = sp - pv;
    float integ= o->state[0] + Ki*err*dt;
    float deriv= Kd*(err - o->state[1])/dt;
    float out  = Kp*err + integ + deriv;
    if      (out > omax) { out = omax; integ -= Ki*err*dt; }   // anti-windup
    else if (out < omin) { out = omin; integ -= Ki*err*dt; }
    o->state[0]=integ; o->state[1]=err; o->slots[8].v.f=out;
}
static void ev_mv(obj_inst_t *o, float dt) {
    if (!o->slots[2].v.b) { o->state[0]=0; o->state[1]=0; o->slots[3].v.b=false; return; }
    float on=o->slots[0].v.f, off=o->slots[1].v.f;
    o->state[0] += dt*1000.0f;                      // elapsed ms in current phase
    float dur = (o->state[1] != 0.0f) ? on : off;   // phase 1 = high
    if (dur < 1.0f) dur = 1.0f;
    if (o->state[0] >= dur) { o->state[0]=0; o->state[1] = (o->state[1] != 0.0f) ? 0.0f : 1.0f; }
    o->slots[3].v.b = (o->state[1] != 0.0f);
}
static void ev_ramp(obj_inst_t *o, float dt) {
    float mn=o->slots[0].v.f, mx=o->slots[1].v.f, per=o->slots[2].v.f; int mode=whole(o->slots[3].v.f);
    if (!o->slots[4].v.b) { o->state[0]=0; o->slots[5].v.f=mn; return; }
    if (per < 1.0f) per = 1.0f;
    o->state[0] += dt*1000.0f;
    while (o->state[0] >= per) o->state[0] -= per;
    float frac  = o->state[0]/per;
    float shape = (mode == 1) ? (frac < 0.5f ? frac*2.0f : (1.0f-frac)*2.0f) : frac;  // triangle|sawtooth
    o->slots[5].v.f = mn + (mx-mn)*shape;
}
static void ev_rl(obj_inst_t *o, float dt) {
    float rate=o->slots[0].v.f, tgt=o->slots[1].v.f, cur=o->state[0];
    float step = rate*dt; if (step < 0) step = -step;
    float d = tgt - cur;
    if      (d >  step) cur += step;
    else if (d < -step) cur -= step;
    else                cur  = tgt;
    o->state[0]=cur; o->slots[2].v.f=cur;
}
// ---- Timers & latches ----
static void ev_ondelay(obj_inst_t *o, float dt) {   // slots: delayMs,in,out ; state[0]=elapsed ms
    float delay=o->slots[0].v.f; bool in=o->slots[1].v.b;
    if (in) { o->state[0] += dt*1000.0f; o->slots[2].v.b = (o->state[0] >= delay); }
    else    { o->state[0] = 0;           o->slots[2].v.b = false; }
}
static void ev_offdelay(obj_inst_t *o, float dt) {  // slots: delayMs,in,out ; state[0]=elapsed ms since in fell
    float delay=o->slots[0].v.f; bool in=o->slots[1].v.b;
    if (in) { o->state[0] = 0;           o->slots[2].v.b = true; }
    else    { o->state[0] += dt*1000.0f; o->slots[2].v.b = (o->state[0] < delay); }
}
static void ev_oneshot(obj_inst_t *o, float dt) {   // slots: pulseMs,in,out ; state[0]=remaining,state[1]=last-in
    float pulse=o->slots[0].v.f; bool in=o->slots[1].v.b; bool last=(o->state[1]!=0.0f);
    if (in && !last) o->state[0] = pulse;            // rising edge loads the timer
    o->state[1] = in ? 1.0f : 0.0f;
    bool active = o->state[0] > 0.0f;
    o->slots[2].v.b = active;
    if (active) { o->state[0] -= dt*1000.0f; if (o->state[0] < 0) o->state[0] = 0; }
}
static void ev_srlatch(obj_inst_t *o, float dt) {   // slots: set,reset,out ; reset dominant ; state[0]=q
    (void)dt; bool s=o->slots[0].v.b, r=o->slots[1].v.b;
    if (r) o->state[0] = 0; else if (s) o->state[0] = 1;
    o->slots[2].v.b = (o->state[0] != 0.0f);
}
static void ev_counter(obj_inst_t *o, float dt) {   // slots: count,reset,out ; state[0]=count,state[1]=last-count
    (void)dt; bool c=o->slots[0].v.b, r=o->slots[1].v.b; bool last=(o->state[1]!=0.0f);
    if (r)              o->state[0] = 0;
    else if (c && !last) o->state[0] += 1.0f;        // count rising edges
    o->state[1] = c ? 1.0f : 0.0f;
    o->slots[2].v.f = o->state[0];
}
// ---- Selectors & switches ----
static void ev_numsw(obj_inst_t *o, float dt) {     // slots: sel,whenTrue,whenFalse,out
    (void)dt; o->slots[3].v.f = o->slots[0].v.b ? o->slots[1].v.f : o->slots[2].v.f;
}
static void ev_boolsw(obj_inst_t *o, float dt) {    // slots: sel,whenTrue,whenFalse,out
    (void)dt; o->slots[3].v.b = o->slots[0].v.b ? o->slots[1].v.b : o->slots[2].v.b;
}
static void ev_select(obj_inst_t *o, float dt) {    // slots: sel,in0,in1,in2,in3,out
    (void)dt; int i=whole(o->slots[0].v.f + 0.5f); if (i<0) i=0; if (i>3) i=3;
    o->slots[5].v.f = o->slots[1+i].v.f;
}
static void ev_hyst(obj_inst_t *o, float dt) {      // slots: highLimit,lowLimit,in,out ; state[0]=q
    (void)dt; float hi=o->slots[0].v.f, lo=o->slots[1].v.f, in=o->slots[2].v.f;
    if (in >= hi) o->state[0] = 1; else if (in <= lo) o->state[0] = 0;
    o->slots[3].v.b = (o->state[0] != 0.0f);
}
// ---- Setpoint & HVAC ----
static void ev_reset(obj_inst_t *o, float dt) {     // slots: inLow,inHigh,outLow,outHigh,in,out (linear reset, clamped)
    (void)dt; float il=o->slots[0].v.f, ih=o->slots[1].v.f, ol=o->slots[2].v.f, oh=o->slots[3].v.f, in=o->slots[4].v.f;
    float t = (ih != il) ? (in - il) / (ih - il) : 0.0f;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    o->slots[5].v.f = ol + (oh - ol) * t;
}
// ---- Psychrometric: moist air from dry-bulb temperature and relative humidity ----
// Formulas of the ASHRAE Handbook - Fundamentals, chapter "Psychrometrics", worked in SI.
static float psy_pws(float t) {                       // saturation pressure in Pa: over ice below 0 degC, over water above
    float k = t + 273.15f;
    return t < 0.0f
        ? expf(-5674.5359f/k + 6.3925247f + k*(-9.677843e-3f + k*(6.2215701e-7f + k*(2.0747825e-9f - 9.484024e-13f*k))) + 4.1635019f*logf(k))
        : expf(-5800.2206f/k + 1.3914993f + k*(-4.8640239e-2f + k*(4.1764768e-5f - 1.4452093e-8f*k)) + 6.5459673f*logf(k));
}
static float psy_w(float pw, float p) { return 0.621945f * pw / (p - pw); }
static float psy_w_wet(float t, float wb, float p) {  // humidity ratio of air at t with this wet-bulb temperature
    float ws = psy_w(psy_pws(wb), p);
    return wb < 0.0f ? ((2830.0f - 0.24f*wb)*ws - 1.006f*(t - wb)) / (2830.0f + 1.86f*t - 2.1f*wb)
                     : ((2501.0f - 2.326f*wb)*ws - 1.006f*(t - wb)) / (2501.0f + 1.86f*t - 4.186f*wb);
}
// slots: temp,rh,imperial,altitude,dewPoint,wetBulb,enthalpy,humRatio,density,fault. Calculates only when an input
// changed. Outside its range the outputs hold their last value and fault is true.
static void ev_psychro(obj_inst_t *o, float dt) { (void)dt;
    bool ip = o->slots[2].v.b;
    float in = o->slots[0].v.f, rh = o->slots[1].v.f, alt = o->slots[3].v.f;
    const float key[STATE_WORDS] = { in, rh, alt, ip ? 1.0f : 0.0f, 1.0f };      // the last 1 says: calculated before
    if (!memcmp(o->state, key, sizeof key)) return;
    memcpy(o->state, key, sizeof key);
    float t = ip ? (in - 32.0f) / 1.8f : in, z = ip ? alt * 0.3048f : alt;
    bool ok = t >= -50.0f && t <= 80.0f && rh >= -5.0f && rh <= 105.0f && z >= -500.0f && z <= 5000.0f;    // false for NaN too
    o->slots[9].v.b = !ok;
    if (!ok) return;
    if (rh < 1.0f)   rh = 1.0f;                       // a sensor near its ends; at 0 % there is no dew point
    if (rh > 100.0f) rh = 100.0f;
    float p = 101325.0f * powf(1.0f - 2.25577e-5f * z, 5.2559f), pw = rh / 100.0f * psy_pws(t), w = psy_w(pw, p);
    float lo = -100.0f, hi = t;
    for (int i = 0; i < 26; i++) { float m = (lo + hi) / 2; if (psy_pws(m) < pw) lo = m; else hi = m; }
    float dew = hi;
    lo = dew; hi = t;
    for (int i = 0; i < 24; i++) { float m = (lo + hi) / 2; if (psy_w_wet(t, m, p) < w) lo = m; else hi = m; }
    float wet = hi, rho = p * (1.0f + w) / (287.042f * (t + 273.15f) * (1.0f + 1.607858f * w));
    o->slots[4].v.f = ip ? dew * 1.8f + 32.0f : dew;
    o->slots[5].v.f = ip ? wet * 1.8f + 32.0f : wet;
    // The two unit systems count enthalpy from different points (0 degC and 0 degF), so each has its own formula.
    o->slots[6].v.f = ip ? 0.24f * in + w * (1061.0f + 0.444f * in) : 1.006f * t + w * (2501.0f + 1.86f * t);
    o->slots[7].v.f = w * (ip ? 7000.0f : 1000.0f);   // grains per lb, or g per kg, of dry air
    o->slots[8].v.f = ip ? rho * 0.0624280f : rho;
}
// CurveFit: nPts (x,y) breakpoints (x ascending) -> piecewise-linear interpolation,
// clamped at both ends. slots: in,out,nPts, then x1,y1,x2,y2,...,x15,y15.
static void ev_curve(obj_inst_t *o, float dt) {
    (void)dt;
    float in = o->slots[0].v.f;
    int n = whole(o->slots[2].v.f);
    if (n < 2)  n = 2;
    if (n > 15) n = 15;
    #define CX(k) (o->slots[3 + 2*(k)].v.f)
    #define CY(k) (o->slots[4 + 2*(k)].v.f)
    float out;
    if      (in <= CX(0))   out = CY(0);          // clamp below the first point
    else if (in >= CX(n-1)) out = CY(n-1);        // clamp above the last point
    else {
        out = CY(n-1);
        for (int k = 0; k < n-1; k++) {           // find the bracketing segment
            float xa = CX(k), xb = CX(k+1);
            if (in >= xa && in <= xb) {
                float span = xb - xa;
                out = (span != 0.0f) ? CY(k) + (CY(k+1) - CY(k)) * (in - xa) / span : CY(k);
                break;
            }
        }
    }
    #undef CX
    #undef CY
    o->slots[1].v.f = out;
}
static float not_neg(float v) { return v > 0.0f && v < 1e9f ? v : 0.0f; }      // 0 for NaN too
// ---- Trim and respond (Guideline 36): a setpoint moves in steps by the requests of the zones ----
// slots: enable,requests,start,min,max,delayMin,stepMin,ignore,trim,respond,respondMax,out
// state: setpoint, seconds in this wait, 0 = off, 1 = first delay, 2 = stepping
static void ev_trim(obj_inst_t *o, float dt) {
    float lo = o->slots[3].v.f, hi = o->slots[4].v.f, req = o->slots[1].v.f;
    if (!o->slots[0].v.b || !(o->state[2] > 0.5f)) {
        o->state[0] = o->slots[2].v.f; o->state[1] = 0; o->state[2] = o->slots[0].v.b ? 1.0f : 0.0f;
    } else {
        o->state[1] += dt;
        float wait = (o->state[2] < 1.5f ? o->slots[5].v.f : o->slots[6].v.f) * 60.0f;
        if (!(wait >= 1.0f)) wait = 1.0f;                       // also for NaN
        if (o->state[1] >= wait) {
            float step = o->slots[8].v.f, over = req - o->slots[7].v.f, most = fabsf(o->slots[10].v.f);
            if (over > 0.0f) {
                float add = o->slots[9].v.f * over;
                if (most > 0.0f && fabsf(add) > most) add = add < 0.0f ? -most : most;
                step += add;
            }
            o->state[0] += step; o->state[1] = 0; o->state[2] = 2.0f;
        }
    }
    float v = o->state[0];
    if (!(v >= lo)) v = lo;
    if (v > hi) v = hi;
    o->state[0] = v;                                            // it never runs on beyond a limit
    o->slots[11].v.f = v;
}
// What a VAV box asks of its air handler: colder air and more duct pressure (Guideline 36).
// slots: enable,temp,coolSP,coolLoop,flow,flowOK,flowSP,damper,importance,high,medium,tempSec,pressSec,tempReq,pressReq
// state: seconds above medium, above high, short of air (70 %), very short (50 %), bits: 1 = loop full, 2 = damper open
static void ev_zonereq(obj_inst_t *o, float dt) {
    if (!o->slots[0].v.b) { memset(o->state, 0, sizeof o->state); o->slots[13].v.f = o->slots[14].v.f = 0; return; }
    float over = o->slots[1].v.f - o->slots[2].v.f, loop = o->slots[3].v.f, open = o->slots[7].v.f;
    float flow = o->slots[4].v.f, want = o->slots[6].v.f, k = not_neg(o->slots[8].v.f);
    int bits = whole(o->state[4]);
    if (loop > 95.0f) bits |= 1; else if (!(loop >= 85.0f)) bits &= ~1;
    if (open > 95.0f) bits |= 2; else if (!(open >= 85.0f)) bits &= ~2;
    o->state[4] = (float)bits;
    bool air = o->slots[5].v.b && want > 0.0f && open > 95.0f;  // a failed flow sensor leaves the damper to judge by
    const bool on[4] = { loop > 95.0f && over >= o->slots[10].v.f, loop > 95.0f && over >= o->slots[9].v.f,
                         air && flow < 0.7f * want, air && flow < 0.5f * want };
    for (int i = 0; i < 4; i++) o->state[i] = !on[i] ? 0.0f : o->state[i] < 1e6f ? o->state[i] + dt : o->state[i];
    float ts = o->slots[11].v.f, ps = o->slots[12].v.f;
    o->slots[13].v.f = k * (on[1] && o->state[1] >= ts ? 3.0f : on[0] && o->state[0] >= ts ? 2.0f : (bits & 1) ? 1.0f : 0.0f);
    o->slots[14].v.f = k * (on[3] && o->state[3] >= ps ? 3.0f : on[2] && o->state[2] >= ps ? 2.0f : (bits & 2) ? 1.0f : 0.0f);
}
// The requests of up to four boxes, added up. A box that is not reachable counts as none, and is reported after lostSec.
// slots: temp1,press1,ok1 .. temp4,press4,ok4,tempMore,pressMore,lostMore,lostSec,tempReq,pressReq,lost
static void ev_reqtotal(obj_inst_t *o, float dt) {
    float t = not_neg(o->slots[12].v.f), p = not_neg(o->slots[13].v.f);
    bool lost = o->slots[14].v.b;
    for (int i = 0; i < 4; i++) {
        if (o->slots[3 * i + 2].v.b) { t += not_neg(o->slots[3 * i].v.f); p += not_neg(o->slots[3 * i + 1].v.f); o->state[i] = 0; continue; }
        if (o->state[i] < 1e6f) o->state[i] += dt;
        if (!(o->state[i] < o->slots[15].v.f)) lost = true;
    }
    o->slots[16].v.f = t; o->slots[17].v.f = p; o->slots[18].v.b = lost;
}
// ---- AirFaults: faults of an air handler, found by its temperatures (after the fault conditions of Guideline 36) ----
// A condition must last delayMin, measured in seconds that count up while it is there and six times as fast down while
// it is not, so noise neither starts nor ends an alarm. Nothing is judged while the unit is off, for modeMin after a
// start or a change of mode, or with a failed sensor; the alarms then stay as they are.
// slots: enable,supply,mixed,ret,outdoor,supplySP,heat,cool,damper,econOK,sensorBad,mode,reset,
//        fanRise,supplyErr,mixedErr,outdoorErr,minDiff,flowErr,follow,modeMin,delayMin,ignore,
//        sensors,coolLeak,heatLeak,noHeat,noCool,both,offSetpoint,economizer,any,code
// state: 16-bit numbers: seconds of each fault (8), seconds since the start, milliseconds + 1024 * mode
#define AF_FAULTS 8
#define AF_OUT    23
static void ev_airfaults(obj_inst_t *o, float dt) {
    uint16_t c[10];
    _Static_assert(sizeof c == sizeof o->state, "AirFaults keeps its counters in the state words");
    memcpy(c, o->state, sizeof c);
    #define F(i) (o->slots[i].v.f)
    #define B(i) (o->slots[i].v.b)
    int ms = (c[9] & 1023) + whole(dt * 1000.0f + 0.5f), n = ms / 1000, mode = whole(F(11));
    if (n > 60000) n = 60000;
    if (mode < 0 || mode > 63) mode = 63;
    if (!B(0) || mode != c[9] >> 10) {                          // a fault not yet reported starts again
        c[8] = 0;
        for (int i = 0; i < AF_FAULTS; i++) if (!B(AF_OUT + i)) c[i] = 0;
    } else c[8] = (uint16_t)(c[8] + n > 60000 ? 60000 : c[8] + n);
    c[9] = (uint16_t)(ms % 1000 + 1024 * mode);
    if (B(12)) {
        memset(c, 0, AF_FAULTS * sizeof c[0]);
        for (int i = 0; i < AF_FAULTS; i++) B(AF_OUT + i) = false;
    } else if (B(0) && !B(10) && (float)c[8] >= 60.0f * F(20)) {
        float sup = F(1), mix = F(2), ret = F(3), out = F(4), sp = F(5), heat = F(6), cool = F(7), pos = F(8);
        float rise = F(13), es = F(14), em = F(15), eo = F(16), diff = out - ret, follow = F(19);
        bool heating = heat >= 5.0f && cool <= 1.0f, cooling = cool >= 5.0f && heat <= 1.0f, idle = heat <= 1.0f && cool <= 1.0f;
        bool track = follow > 0.0f, on[AF_FAULTS];
        on[0] = mix + em < fminf(ret - es, out - eo) || mix - em > fmaxf(ret + es, out + eo);
        bool ok = !on[0];                                       // the mixed air sensor can be believed
        float both = sqrtf(es * es + em * em), off = fabsf(mix - (ret + diff * pos / 100.0f));
        on[1] = ok && idle && sup - rise < mix - both;
        on[2] = ok && idle && sup - rise > mix + both;
        // Without a setpoint (stages), full heating or cooling must change the air by more than the sensor error.
        on[3] = heating && ((ok && sup + es <= mix - em + rise) || (heat >= 99.0f && (track ? sup < sp - es : ok && sup - rise < mix + em)));
        on[4] = cooling && ((ok && sup - es - rise >= mix + em) || (cool >= 99.0f && (track ? sup > sp + es : ok && sup - rise > mix - em)));
        on[5] = heat >= 5.0f && cool >= 5.0f;
        on[6] = track && fabsf(sup - sp) > follow && heat < 99.0f && cool < 99.0f;
        float allow = F(18) + (pos > 50.0f ? 20.0f : 0.0f);     // dampers are not linear
        bool share = fabsf(diff) >= F(17) && off > em && off > fabsf(diff) * allow / 100.0f;
        bool full = pos >= 99.0f && (fabsf(mix - out) > sqrtf(em * em + eo * eo) || (cooling && track && out + eo < sp - rise - es));
        bool unused = B(9) && cooling && pos < 90.0f && -diff >= F(17);
        on[7] = ok && (share || full || unused);
        float need = 60.0f * F(21);
        if (!(need > 0.0f)) need = 0.0f;
        if (need > 60000.0f) need = 60000.0f;
        for (int k = whole(F(22)); k > 0; k /= 10) if (k % 10 >= 1 && k % 10 <= AF_FAULTS) on[k % 10 - 1] = false;
        for (int i = 0; i < AF_FAULTS; i++) {
            if (on[i]) {
                c[i] = (uint16_t)(c[i] + n > 60000 ? 60000 : c[i] + n);
                if ((float)c[i] >= need) { c[i] = (uint16_t)need; B(AF_OUT + i) = true; }
            } else {
                c[i] = (uint16_t)(c[i] > 6 * n ? c[i] - 6 * n : 0);
                if (!c[i]) B(AF_OUT + i) = false;
            }
        }
    }
    int first = 0;
    for (int i = AF_FAULTS; i-- > 0;) if (B(AF_OUT + i)) first = i + 1;
    B(AF_OUT + 8) = first > 0;
    F(AF_OUT + 9) = (float)first;
    #undef F
    #undef B
    memcpy(o->state, c, sizeof c);
}
// ---- Ventilation: outdoor airflow of one zone and the damper position for it (the method of ASHRAE 62.1) ----
// (perPerson * people + perArea * area) / ez, or givenFlow when an engineer calculated it. With CO2 limits the flow
// moves between the part for the area alone and the full flow; anything doubtful gives the full flow. The damper
// positions are measured on site. Units are those of the rates: L/s and m2, or CFM and ft2.
// slots: occupied,designPos,co2,co2OK,area,people,perPerson,perArea,ez,givenFlow,imperial,measured,areaPos,co2Low,co2High,
//        flow,ready,position,designFlow,areaFlow
static void ev_vent(obj_inst_t *o, float dt) { (void)dt;
    float ez = o->slots[8].v.f, given = not_neg(o->slots[9].v.f), co2 = o->slots[2].v.f, lo = o->slots[13].v.f, hi = o->slots[14].v.f;
    if (!(ez > 0.0f)) ez = 1.0f;
    float area = not_neg(o->slots[7].v.f) * not_neg(o->slots[4].v.f) / ez;
    float full = given > 0.0f ? given : not_neg(o->slots[6].v.f) * not_neg(o->slots[5].v.f) / ez + area;
    if (area > full || !(area > 0.0f)) area = full;       // no known minimum: nothing to reduce to
    float share = 1.0f;                                   // below 200 ppm it is no reading: outdoor air has about 400
    if (hi > lo && o->slots[3].v.b && co2 >= 200.0f) share = (co2 - lo) / (hi - lo);
    if (!(share < 1.0f)) share = 1.0f;
    if (share < 0.0f)    share = 0.0f;
    float pos = not_neg(o->slots[1].v.f), pos0 = not_neg(o->slots[12].v.f);
    if (pos > 100.0f) pos = 100.0f;
    if (pos0 > pos || !(pos0 > 0.0f)) pos0 = pos;      // not measured: no reduction
    bool on = o->slots[0].v.b;
    o->slots[15].v.f = on ? area + (full - area) * share : 0.0f;
    o->slots[17].v.f = on ? pos0 + (pos - pos0) * share : 0.0f;
    o->slots[18].v.f = full;
    o->slots[19].v.f = area;
    o->slots[16].v.b = full > 0.0f && o->slots[11].v.b;
}
static void ev_tstat(obj_inst_t *o, float dt) {     // slots: cv,sp,diff,action,out ; state[0]=out
    (void)dt;
    float cv=o->slots[0].v.f, sp=o->slots[1].v.f, diff=o->slots[2].v.f;
    int reverse = (o->slots[3].v.f != 0.0f);        // 0=direct(cool), 1=reverse(heat)
    float hi = sp + diff/2.0f, lo = sp - diff/2.0f;
    if (reverse) {                                  // heating: on below the band, off above it
        if (cv <= lo) o->state[0] = 1;
        else if (cv >= hi) o->state[0] = 0;
    } else {                                        // cooling: on above the band, off below it
        if (cv >= hi) o->state[0] = 1;
        else if (cv <= lo) o->state[0] = 0;
    }
    o->slots[4].v.b = (o->state[0] != 0.0f);
}
static void ev_seqlin(obj_inst_t *o, float dt) {    // slots: in,inMin,inMax,numOut,out1..out4
    (void)dt;
    float in=o->slots[0].v.f, lo=o->slots[1].v.f, hi=o->slots[2].v.f;
    int n=whole(o->slots[3].v.f);
    if (n < 1) n = 1;
    if (n > 4) n = 4;
    float span = hi - lo;
    float f = (span != 0.0f) ? (in - lo)/span : 0.0f;
    if (f < 0) f = 0;
    if (f > 1) f = 1;
    int active = (int)(f * n + 1e-4f);              // how many stages are energised (0..n)
    if (active > n) active = n;
    for (int k = 0; k < 4; k++)                     // out1 first-on / last-off; stages above numOut stay off
        o->slots[4+k].v.b = (k < active);
}
static void ev_binout(obj_inst_t *o, float dt) { (void)dt; // slots: pin,boInst,in1,en1,in5,en5,in16,en16,relinqDef,out,prio
    int pin = whole(o->slots[0].v.f), bo = whole(o->slots[1].v.f);
    float v1 = o->slots[2].v.b?1:0, v5 = o->slots[4].v.b?1:0, v16 = o->slots[6].v.b?1:0;
    float relq = o->slots[8].v.b?1:0, eff; int ap;
    if (bo >= 0) bac_drive(o, BAC_PT_BO, bo, 2,4,6, 3,5,7, v1,v5,v16, relq, &eff, &ap);
    else         local_drive(o,             2,4,6, 3,5,7, v1,v5,v16, relq, &eff, &ap);
    bool v = (eff != 0.0f);
    if (pin >= 0) gpio_set_level(pin, v ? 1 : 0);
    o->slots[9].v.b = v;
    o->slots[10].v.f = (float)ap;
}
#ifdef ESP_ENGINE_BOARD_IO
// ---- Board points (UI1..16, AO1..8, DO1..8; see board_io.h) ----
// UniversalInput: ch,sigType,scaleLow,scaleHigh,offset,aiInst,units,out,fault.
// Temperature types read in degC, or in degF when units is 64 (BACnet degrees-fahrenheit); 0-10 V and 4-20 mA scale to scaleLow..scaleHigh.
// On a fault, out holds the last good value and `fault` goes true so logic can react.
static void ev_uniin(obj_inst_t *o, float dt) { (void)dt;
    int ch = whole(o->slots[0].v.f), sig = whole(o->slots[1].v.f);
    float lo = o->slots[2].v.f, hi = o->slots[3].v.f, v = 0;
    bool ok = ch >= 1 && ch <= BOARD_UI_COUNT && board_ui_read(ch, (ui_sig_t)sig, &v);
    if (ok) {
        if      (sig == UI_SIG_0_10V)  v = lo + (hi - lo) * v / 10.0f;
        else if (sig == UI_SIG_4_20MA) v = lo + (hi - lo) * (v - 4.0f) / 16.0f;
        else if (whole(o->slots[6].v.f) == 64) v = v * 1.8f + 32.0f;
        o->slots[7].v.f = v + o->slots[4].v.f;
    }
    o->slots[8].v.b = !ok;
    int ai = whole(o->slots[5].v.f);
    if (ai >= 0) bacnet_pub_ai(ai, o->slots[7].v.f);
}
static void ev_unict(obj_inst_t *o, float dt) { (void)dt;   // slots: ch,invert,biInst,out
    int ch = whole(o->slots[0].v.f), bi = whole(o->slots[2].v.f);
    bool closed = ch >= 1 && ch <= BOARD_UI_COUNT && board_ui_contact(ch);
    o->slots[3].v.b = o->slots[1].v.b ? !closed : closed;
    if (bi >= 0) bacnet_pub_bi(bi, o->slots[3].v.b);
}
static void ev_bdao(obj_inst_t *o, float dt) { (void)dt;    // ch,aoInst,in1,en1,in5,en5,in16,en16,relinqDef,out,prio
    int ch = whole(o->slots[0].v.f), ao = whole(o->slots[1].v.f);
    float eff; int ap;
    if (ao >= 0) bac_drive(o, BAC_PT_AO, ao, 2,4,6, 3,5,7, o->slots[2].v.f, o->slots[4].v.f, o->slots[6].v.f,
                           o->slots[8].v.f, &eff, &ap);
    else         local_drive(o, 2,4,6, 3,5,7, o->slots[2].v.f, o->slots[4].v.f, o->slots[6].v.f,
                             o->slots[8].v.f, &eff, &ap);
    if (!(eff > 0.0f)) eff = 0.0f;                          // percent; also catches NaN
    if (eff > 100.0f)  eff = 100.0f;
    if (ch >= 1 && ch <= BOARD_AO_COUNT) board_ao_write(ch, eff);
    o->slots[9].v.f  = eff;
    o->slots[10].v.f = (float)ap;
}
static void ev_bddo(obj_inst_t *o, float dt) { (void)dt;    // ch,boInst,in1,en1,in5,en5,in16,en16,relinqDef,out,prio
    int ch = whole(o->slots[0].v.f), bo = whole(o->slots[1].v.f);
    float v1 = o->slots[2].v.b?1:0, v5 = o->slots[4].v.b?1:0, v16 = o->slots[6].v.b?1:0;
    float relq = o->slots[8].v.b?1:0, eff; int ap;
    if (bo >= 0) bac_drive(o, BAC_PT_BO, bo, 2,4,6, 3,5,7, v1,v5,v16, relq, &eff, &ap);
    else         local_drive(o, 2,4,6, 3,5,7, v1,v5,v16, relq, &eff, &ap);
    if (ch >= 1 && ch <= BOARD_DO_COUNT) board_do_write(ch, eff != 0.0f);
    o->slots[9].v.b  = (eff != 0.0f);
    o->slots[10].v.f = (float)ap;
}
#endif
// ---- BACnet objects ----
static void ev_bacsrv(obj_inst_t *o, float dt) { (void)dt; o->slots[4].v.b = bacnet_bridge_running(); }
static void ev_bacav(obj_inst_t *o, float dt) { (void)dt;   // slots: inst,in1,en1,in5,en5,in16,en16,relinqDef,out,prio
    int inst = whole(o->slots[0].v.f);
    float eff; int ap;
    bac_drive(o, BAC_PT_AV, inst, 1,3,5, 2,4,6,
              o->slots[1].v.f, o->slots[3].v.f, o->slots[5].v.f, o->slots[7].v.f, &eff, &ap);
    o->slots[8].v.f = eff;
    o->slots[9].v.f = (float)ap;
}
static void ev_bacbv(obj_inst_t *o, float dt) { (void)dt;   // slots: inst,in1,en1,in5,en5,in16,en16,relinqDef,out,prio
    int inst = whole(o->slots[0].v.f);
    float eff; int ap;
    bac_drive(o, BAC_PT_BV, inst, 1,3,5, 2,4,6,
              o->slots[1].v.b?1:0, o->slots[3].v.b?1:0, o->slots[5].v.b?1:0, o->slots[7].v.b?1:0, &eff, &ap);
    o->slots[8].v.b = (eff != 0.0f);
    o->slots[9].v.f = (float)ap;
}
// ---- Supervisor: the operating mode from the BMS, a watch on the BMS, and the after-hours button ----
// The mode is a Multi-state Value (1 occupied, 2 unoccupied, 3 warm-up, 4 cool-down) or, with binary, a Binary Value
// (occupied or not). The supervisor has to repeat its write: without one for timeoutMin, fault is true and fallback
// is used. The priority array is left alone, so the mode is back with the next write.
// slots: inst,binary,timeoutMin,fallback,afterMin,afterHours,mode,occupied,run,warmUp,coolDown,fault
// state: writes seen, seconds since the last, after-hours seconds left, part of a second, 1 primed + 2 button
static void ev_super(obj_inst_t *o, float dt) {
    enum { OCC = 1, UNOCC, WARM, COOL };
    int inst = whole(o->slots[0].v.f), fb = whole(o->slots[3].v.f);
    bool bin = o->slots[1].v.b, press = o->slots[5].v.b;
    float limit = o->slots[2].v.f * 60.0f, after = o->slots[4].v.f * 60.0f, *st = o->state, v;
    if (fb < OCC || fb > COOL) fb = OCC;
    bac_pt_t pt = bin ? BAC_PT_BV : BAC_PT_MSV;
    bacnet_relinquish_default(pt, inst, bin ? fb != UNOCC : (float)fb);
    int n = (int)(bacnet_client_writes(pt, inst) & 0xFFFFFF), flags = (int)st[4];   // 24 bits are exact in a float
    if (!flags || n != (int)st[0]) { st[0] = (float)n; st[1] = 0; }
    if (flags && press && !(flags & 2)) st[2] = after > 0 ? after : 0;   // a button held at power-up does not count
    st[4] = press ? 3 : 1;
    // Whole seconds: adding 10 ms to hours in one float would run up to 5 % off.
    st[3] += dt;
    if (st[3] >= 1.0f) {
        float s = floorf(st[3]);
        st[3] -= s;
        if (st[1] < 1e7f) st[1] += s;
        st[2] = st[2] > s ? st[2] - s : 0;
    }
    bool lost = limit > 0 && st[1] >= limit;
    int mode = fb;
    if (!lost && bacnet_effective_pt(pt, inst, &v)) mode = bin ? (v != 0 ? OCC : UNOCC) : whole(v);
    if (mode < OCC || mode > COOL) mode = fb;
    if (st[2] > 0) mode = OCC;
    o->slots[6].v.f  = (float)mode;
    o->slots[7].v.b  = mode == OCC;
    o->slots[8].v.b  = mode != UNOCC;
    o->slots[9].v.b  = mode == WARM;
    o->slots[10].v.b = mode == COOL;
    o->slots[11].v.b = lost;
}
static void ev_rgb(obj_inst_t *o, float dt) { (void)dt;
    if (!o->hw || !o->hw2) return;
    int n = whole(o->slots[1].v.f); if (n < 1) n = 1; if (n > 16) n = 16;
    uint8_t r=clamp255(o->slots[2].v.f), g=clamp255(o->slots[3].v.f), b=clamp255(o->slots[4].v.f);
    uint8_t buf[48];
    for (int i = 0; i < n; i++) { buf[i*3]=g; buf[i*3+1]=r; buf[i*3+2]=b; }   // WS2812 GRB order
    rmt_transmit_config_t tx = { .loop_count = 0 };
    rmt_transmit((rmt_channel_handle_t)o->hw, (rmt_encoder_handle_t)o->hw2, buf, n*3, &tx);
    rmt_tx_wait_all_done((rmt_channel_handle_t)o->hw, 50);
}

// --------------------------------------------------------------------------
// bind / unbind
// --------------------------------------------------------------------------
static esp_err_t bd_gpio(obj_inst_t *o, gpio_mode_t mode) {
    int pin = whole(o->slots[0].v.f);
    if (pin < 0) return ESP_OK;   // pin = -1 => object disabled (no HW), not an error
    gpio_config_t c = {
        .pin_bit_mask = 1ULL << pin, .mode = mode,
        .pull_up_en = 0, .pull_down_en = 0, .intr_type = GPIO_INTR_DISABLE,
    };
    return gpio_config(&c);
}
static esp_err_t bd_binin(obj_inst_t *o) {
    int pin = whole(o->slots[0].v.f);
    if (pin < 0) return ESP_OK;   // pin = -1 => disabled
    int pull = whole(o->slots[1].v.f);                       // 0=none, 1=up, 2=down
    gpio_config_t c = {
        .pin_bit_mask = 1ULL << pin, .mode = GPIO_MODE_INPUT,
        .pull_up_en   = (pull == 1) ? GPIO_PULLUP_ENABLE   : GPIO_PULLUP_DISABLE,
        .pull_down_en = (pull == 2) ? GPIO_PULLDOWN_ENABLE : GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    return gpio_config(&c);
}
static esp_err_t bd_binout(obj_inst_t *o) { return bd_gpio(o, GPIO_MODE_OUTPUT); }

static esp_err_t bd_anain(obj_inst_t *o) {
    int pin = whole(o->slots[0].v.f);
    if (pin < 0) return ESP_OK;   // pin = -1 => disabled
    int ch = adc_channel_for(pin);
    if (ch < 0) return ESP_ERR_INVALID_ARG;
    adc_ensure();
    if (!s_adc) return ESP_FAIL;
    o->hw_aux = ch;
    adc_oneshot_chan_cfg_t c = { .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_DEFAULT };
    return adc_oneshot_config_channel(s_adc, ch, &c);
}

static esp_err_t bd_rgb(obj_inst_t *o) {
    int pin = whole(o->slots[0].v.f);
    if (pin < 0) return ESP_OK;   // pin = -1 => disabled
    rmt_tx_channel_config_t cc = {
        .clk_src = RMT_CLK_SRC_DEFAULT, .gpio_num = pin,
        .mem_block_symbols = 64, .resolution_hz = 10000000, .trans_queue_depth = 4,
    };
    rmt_channel_handle_t ch = NULL;
    esp_err_t e = rmt_new_tx_channel(&cc, &ch);
    if (e != ESP_OK) return e;
    // WS2812 bit cells at 0.1 us/tick: 0 = 0.3us hi + 0.9us lo; 1 = 0.9us hi + 0.3us lo.
    rmt_bytes_encoder_config_t ec = {
        .bit0 = { .level0 = 1, .duration0 = 3, .level1 = 0, .duration1 = 9 },
        .bit1 = { .level0 = 1, .duration0 = 9, .level1 = 0, .duration1 = 3 },
        .flags = { .msb_first = 1 },
    };
    rmt_encoder_handle_t enc = NULL;
    e = rmt_new_bytes_encoder(&ec, &enc);
    if (e != ESP_OK) { rmt_del_channel(ch); return e; }
    e = rmt_enable(ch);
    if (e != ESP_OK) { rmt_del_encoder(enc); rmt_del_channel(ch); return e; }
    o->hw = ch; o->hw2 = enc;
    return ESP_OK;
}
static void ub_rgb(obj_inst_t *o) {
    if (o->hw)  { rmt_disable((rmt_channel_handle_t)o->hw); rmt_del_channel((rmt_channel_handle_t)o->hw); o->hw = NULL; }
    if (o->hw2) { rmt_del_encoder((rmt_encoder_handle_t)o->hw2); o->hw2 = NULL; }
}

// ---- AnalogOutput: slots pin,aoInst,in1,en1,in5,en5,in16,en16,relinqDef,out,prio ----
// Priority arbitration + commandable BACnet AO. The ESP32-S3 has no DAC: `out` carries
// the effective command, and the pin slot is unused, kept so that 1.x backups load.
static const slot_def_t sd_anaout[] = {{"pin",DIR_CONFIG,VT_FLOAT,25},{"aoInst",DIR_CONFIG,VT_FLOAT,-1},
                                       {"in1",DIR_IN,VT_FLOAT,0},{"en1",DIR_IN,VT_BOOL,1},
                                       {"in5",DIR_IN,VT_FLOAT,0},{"en5",DIR_IN,VT_BOOL,1},
                                       {"in16",DIR_IN,VT_FLOAT,0},{"en16",DIR_IN,VT_BOOL,1},
                                       {"relinqDef",DIR_CONFIG,VT_FLOAT,0},
                                       {"out",DIR_OUT,VT_FLOAT,0},{"prio",DIR_OUT,VT_FLOAT,0},
                                       {"units",DIR_CONFIG,VT_FLOAT,62}};
static void ev_anaout(obj_inst_t *o, float dt) { (void)dt;
    int ao = whole(o->slots[1].v.f);
    float relq = o->slots[8].v.f, eff; int ap;
    if (ao >= 0) bac_drive(o, BAC_PT_AO, ao, 2,4,6, 3,5,7,
                           o->slots[2].v.f, o->slots[4].v.f, o->slots[6].v.f, relq, &eff, &ap);
    else         local_drive(o,             2,4,6, 3,5,7,
                           o->slots[2].v.f, o->slots[4].v.f, o->slots[6].v.f, relq, &eff, &ap);
    o->slots[9].v.f = eff;                                   // out mirrors the effective command
    o->slots[10].v.f = (float)ap;
}

// --------------------------------------------------------------------------
// Formula: out = f(X,Y,Z,W) for a user-typed expression, with four tunable
// constants a,b,c,d (DIR_CONFIG slots) substituted at compile time. The source
// string lives in o->expr (strdup'd at parse); bind compiles it ONCE to an RPN
// program kept in o->hw, so a scan never re-parses text. The eval recomputes only
// when an input changes (state[0..3]=last X/Y/Z/W, state[4]=primed); editing a
// param re-binds (apply_slot_locked does unbind+bind), so it recompiles with the
// new value. A bad expression is rejected at apply/live-edit; if o->hw is ever
// NULL here, out holds 0.
// --------------------------------------------------------------------------
static esp_err_t bd_formula(obj_inst_t *o) {
    if (o->hw) { expr_free((expr_program_t *)o->hw); o->hw = NULL; }
    if (o->expr && o->expr[0]) {
        char eb[48]; int col = 0;
        const float prm[EXPR_NPARAMS] = { o->slots[4].v.f, o->slots[5].v.f, o->slots[6].v.f, o->slots[7].v.f };
        o->hw = expr_compile(o->expr, prm, eb, sizeof eb, &col);   // NULL if invalid (already validated at apply)
        if (!o->hw) ESP_LOGW(TAG, "formula compile failed for '%s': %s (col %d)", o->name, eb, col);
    }
    o->state[4] = 0.0f;   // force a recompute on the next scan (state[0..3]=last X/Y/Z/W)
    return ESP_OK;        // never fail the whole program over one formula
}
static void ub_formula(obj_inst_t *o) {
    // Free ONLY the compiled program. o->expr is the source string and must survive
    // an unbind -- apply_slot_locked() does unbind+bind on every live slot edit, and
    // bd_formula recompiles from o->expr. The string is freed at program-destruction
    // sites (engine.c: del_object, the apply/clear swap, and the apply error paths).
    if (o->hw) { expr_free((expr_program_t *)o->hw); o->hw = NULL; }
}
static void ev_formula(obj_inst_t *o, float dt) {
    (void)dt;
    float x = o->slots[0].v.f, y = o->slots[1].v.f, z = o->slots[2].v.f, w = o->slots[3].v.f;
    // Recompute only when an input changed since the last eval (scope's requirement).
    // state[0..3] = last X/Y/Z/W, state[4] = primed. Params a..d are compiled in by
    // bd_formula, which re-primes on any slot edit, so they need no tracking here.
    if (o->state[4] != 0.0f && x == o->state[0] && y == o->state[1] && z == o->state[2] && w == o->state[3]) return;
    o->state[0] = x; o->state[1] = y; o->state[2] = z; o->state[3] = w; o->state[4] = 1.0f;
    o->slots[8].v.f = o->hw ? expr_eval((const expr_program_t *)o->hw, x, y, z, w) : 0.0f;
    // A non-finite result (e.g. ln of a negative) is zeroed by the scan-level backstop.
}

// --------------------------------------------------------------------------
// slot definitions
// --------------------------------------------------------------------------
static const slot_def_t sd_binin[] = {{"pin",DIR_CONFIG,VT_FLOAT,-1},{"pull",DIR_CONFIG,VT_FLOAT,1},
                                      {"invert",DIR_CONFIG,VT_BOOL,0},{"biInst",DIR_CONFIG,VT_FLOAT,-1},
                                      {"out",DIR_OUT,VT_BOOL,0}};
static const slot_def_t sd_anain[] = {{"pin",DIR_CONFIG,VT_FLOAT,-1},{"aiInst",DIR_CONFIG,VT_FLOAT,-1},
                                      {"out",DIR_OUT,VT_FLOAT,0},{"units",DIR_CONFIG,VT_FLOAT,62}};
static const slot_def_t sd_add2[]  = {{"a",DIR_IN,VT_FLOAT,0},{"b",DIR_IN,VT_FLOAT,0},{"out",DIR_OUT,VT_FLOAT,0}};
static const slot_def_t sd_cmp[]   = {{"a",DIR_IN,VT_FLOAT,0},{"b",DIR_IN,VT_FLOAT,0},{"out",DIR_OUT,VT_BOOL,0}};
static const slot_def_t sd_gate2[] = {{"a",DIR_IN,VT_BOOL,0},{"b",DIR_IN,VT_BOOL,0},{"out",DIR_OUT,VT_BOOL,0}};
static const slot_def_t sd_not[]   = {{"a",DIR_IN,VT_BOOL,0},{"out",DIR_OUT,VT_BOOL,0}};
static const slot_def_t sd_pid[]   = {{"Kp",DIR_CONFIG,VT_FLOAT,1},{"Ki",DIR_CONFIG,VT_FLOAT,0},{"Kd",DIR_CONFIG,VT_FLOAT,0},
                                      {"outMin",DIR_CONFIG,VT_FLOAT,0},{"outMax",DIR_CONFIG,VT_FLOAT,100},
                                      {"sp",DIR_IN,VT_FLOAT,0},{"pv",DIR_IN,VT_FLOAT,0},{"enable",DIR_IN,VT_BOOL,1},
                                      {"cv",DIR_OUT,VT_FLOAT,0}};
static const slot_def_t sd_mv[]    = {{"onMs",DIR_CONFIG,VT_FLOAT,500},{"offMs",DIR_CONFIG,VT_FLOAT,500},
                                      {"enable",DIR_IN,VT_BOOL,1},{"out",DIR_OUT,VT_BOOL,0}};
static const slot_def_t sd_ramp[]  = {{"min",DIR_CONFIG,VT_FLOAT,0},{"max",DIR_CONFIG,VT_FLOAT,100},
                                      {"periodMs",DIR_CONFIG,VT_FLOAT,1000},{"mode",DIR_CONFIG,VT_FLOAT,0},
                                      {"enable",DIR_IN,VT_BOOL,1},{"out",DIR_OUT,VT_FLOAT,0}};
static const slot_def_t sd_rl[]    = {{"rate",DIR_CONFIG,VT_FLOAT,10},{"target",DIR_IN,VT_FLOAT,0},{"out",DIR_OUT,VT_FLOAT,0}};
// sd_add2 (a,b float -> out float), sd_cmp (a,b float -> out bool) and sd_gate2
// (a,b bool -> out bool) are reused across the math / compare / logic families.
static const slot_def_t sd_math1[] = {{"a",DIR_IN,VT_FLOAT,0},{"out",DIR_OUT,VT_FLOAT,0}};
// Formula: four float inputs X/Y/Z/W -> one float out, plus four tunable constants
// a/b/c/d (DIR_CONFIG) usable in the expression. The expression itself is not a slot
// (slots are numeric); it lives in o->expr and is edited via the property panel.
// Slot order is fixed: X0 Y1 Z2 W3 a4 b5 c6 d7 out8 (bd/ev_formula index by this).
static const slot_def_t sd_formula[]={{"X",DIR_IN,VT_FLOAT,0},{"Y",DIR_IN,VT_FLOAT,0},
                                      {"Z",DIR_IN,VT_FLOAT,0},{"W",DIR_IN,VT_FLOAT,0},
                                      {"a",DIR_CONFIG,VT_FLOAT,0},{"b",DIR_CONFIG,VT_FLOAT,0},
                                      {"c",DIR_CONFIG,VT_FLOAT,0},{"d",DIR_CONFIG,VT_FLOAT,0},
                                      {"out",DIR_OUT,VT_FLOAT,0}};
static const slot_def_t sd_delay[] = {{"delayMs",DIR_CONFIG,VT_FLOAT,1000},{"in",DIR_IN,VT_BOOL,0},{"out",DIR_OUT,VT_BOOL,0}};
static const slot_def_t sd_oneshot[]={{"pulseMs",DIR_CONFIG,VT_FLOAT,1000},{"in",DIR_IN,VT_BOOL,0},{"out",DIR_OUT,VT_BOOL,0}};
static const slot_def_t sd_srlatch[]={{"set",DIR_IN,VT_BOOL,0},{"reset",DIR_IN,VT_BOOL,0},{"out",DIR_OUT,VT_BOOL,0}};
static const slot_def_t sd_counter[]={{"count",DIR_IN,VT_BOOL,0},{"reset",DIR_IN,VT_BOOL,0},{"out",DIR_OUT,VT_FLOAT,0}};
static const slot_def_t sd_numsw[] = {{"sel",DIR_IN,VT_BOOL,0},{"whenTrue",DIR_IN,VT_FLOAT,0},{"whenFalse",DIR_IN,VT_FLOAT,0},{"out",DIR_OUT,VT_FLOAT,0}};
static const slot_def_t sd_boolsw[]= {{"sel",DIR_IN,VT_BOOL,0},{"whenTrue",DIR_IN,VT_BOOL,0},{"whenFalse",DIR_IN,VT_BOOL,0},{"out",DIR_OUT,VT_BOOL,0}};
static const slot_def_t sd_select[]= {{"sel",DIR_IN,VT_FLOAT,0},{"in0",DIR_IN,VT_FLOAT,0},{"in1",DIR_IN,VT_FLOAT,0},
                                      {"in2",DIR_IN,VT_FLOAT,0},{"in3",DIR_IN,VT_FLOAT,0},{"out",DIR_OUT,VT_FLOAT,0}};
static const slot_def_t sd_hyst[]  = {{"highLimit",DIR_CONFIG,VT_FLOAT,1},{"lowLimit",DIR_CONFIG,VT_FLOAT,0},
                                      {"in",DIR_IN,VT_FLOAT,0},{"out",DIR_OUT,VT_BOOL,0}};
static const slot_def_t sd_reset[] = {{"inLow",DIR_CONFIG,VT_FLOAT,0},{"inHigh",DIR_CONFIG,VT_FLOAT,100},
                                      {"outLow",DIR_CONFIG,VT_FLOAT,0},{"outHigh",DIR_CONFIG,VT_FLOAT,100},
                                      {"in",DIR_IN,VT_FLOAT,0},{"out",DIR_OUT,VT_FLOAT,0}};
// Tstat: two-position controller with a centred differential (Sp +/- diff/2);
// action 0=direct (cooling: on above the band), 1=reverse (heating: on below it).
static const slot_def_t sd_tstat[] = {{"cv",DIR_IN,VT_FLOAT,0},{"sp",DIR_IN,VT_FLOAT,0},
                                      {"diff",DIR_CONFIG,VT_FLOAT,1},{"action",DIR_CONFIG,VT_FLOAT,0},
                                      {"out",DIR_OUT,VT_BOOL,0}};
// SequenceLinear: stages numOut boolean outputs across the input span (inMin..inMax),
// first-on/last-off. out1 energises first as the demand rises.
static const slot_def_t sd_seqlin[]= {{"in",DIR_IN,VT_FLOAT,0},
                                      {"inMin",DIR_CONFIG,VT_FLOAT,0},{"inMax",DIR_CONFIG,VT_FLOAT,100},{"numOut",DIR_CONFIG,VT_FLOAT,4},
                                      {"out1",DIR_OUT,VT_BOOL,0},{"out2",DIR_OUT,VT_BOOL,0},{"out3",DIR_OUT,VT_BOOL,0},{"out4",DIR_OUT,VT_BOOL,0}};
static const slot_def_t sd_vent[]  = {{"occupied",DIR_IN,VT_BOOL,1},{"designPos",DIR_IN,VT_FLOAT,20},
                                      {"co2",DIR_IN,VT_FLOAT,0},{"co2OK",DIR_IN,VT_BOOL,1},
                                      {"area",DIR_CONFIG,VT_FLOAT,0},{"people",DIR_CONFIG,VT_FLOAT,0},
                                      {"perPerson",DIR_CONFIG,VT_FLOAT,0},{"perArea",DIR_CONFIG,VT_FLOAT,0},
                                      {"ez",DIR_CONFIG,VT_FLOAT,1},{"givenFlow",DIR_CONFIG,VT_FLOAT,0},
                                      {"imperial",DIR_CONFIG,VT_BOOL,0},{"measured",DIR_CONFIG,VT_BOOL,0},
                                      {"areaPos",DIR_CONFIG,VT_FLOAT,0},{"co2Low",DIR_CONFIG,VT_FLOAT,0},
                                      {"co2High",DIR_CONFIG,VT_FLOAT,0},
                                      {"flow",DIR_OUT,VT_FLOAT,0},{"ready",DIR_OUT,VT_BOOL,0},
                                      {"position",DIR_OUT,VT_FLOAT,0},{"designFlow",DIR_OUT,VT_FLOAT,0},
                                      {"areaFlow",DIR_OUT,VT_FLOAT,0}};
static const slot_def_t sd_trim[]  = {{"enable",DIR_IN,VT_BOOL,1},{"requests",DIR_IN,VT_FLOAT,0},
                                      {"start",DIR_CONFIG,VT_FLOAT,0},{"min",DIR_CONFIG,VT_FLOAT,0},{"max",DIR_CONFIG,VT_FLOAT,100},
                                      {"delayMin",DIR_CONFIG,VT_FLOAT,10},{"stepMin",DIR_CONFIG,VT_FLOAT,2},
                                      {"ignore",DIR_CONFIG,VT_FLOAT,2},{"trim",DIR_CONFIG,VT_FLOAT,0},
                                      {"respond",DIR_CONFIG,VT_FLOAT,0},{"respondMax",DIR_CONFIG,VT_FLOAT,0},
                                      {"out",DIR_OUT,VT_FLOAT,0}};
static const slot_def_t sd_zonereq[]={{"enable",DIR_IN,VT_BOOL,1},{"temp",DIR_IN,VT_FLOAT,0},{"coolSP",DIR_IN,VT_FLOAT,0},
                                      {"coolLoop",DIR_IN,VT_FLOAT,0},{"flow",DIR_IN,VT_FLOAT,0},{"flowOK",DIR_IN,VT_BOOL,1},
                                      {"flowSP",DIR_IN,VT_FLOAT,0},{"damper",DIR_IN,VT_FLOAT,0},
                                      {"importance",DIR_CONFIG,VT_FLOAT,1},{"high",DIR_CONFIG,VT_FLOAT,3},
                                      {"medium",DIR_CONFIG,VT_FLOAT,2},{"tempSec",DIR_CONFIG,VT_FLOAT,120},
                                      {"pressSec",DIR_CONFIG,VT_FLOAT,60},
                                      {"tempReq",DIR_OUT,VT_FLOAT,0},{"pressReq",DIR_OUT,VT_FLOAT,0}};
#define BOX(n) {"temp" n,DIR_IN,VT_FLOAT,0},{"press" n,DIR_IN,VT_FLOAT,0},{"ok" n,DIR_IN,VT_BOOL,1}
static const slot_def_t sd_reqtotal[]={BOX("1"),BOX("2"),BOX("3"),BOX("4"),
                                      {"tempMore",DIR_IN,VT_FLOAT,0},{"pressMore",DIR_IN,VT_FLOAT,0},{"lostMore",DIR_IN,VT_BOOL,0},
                                      {"lostSec",DIR_CONFIG,VT_FLOAT,60},
                                      {"tempReq",DIR_OUT,VT_FLOAT,0},{"pressReq",DIR_OUT,VT_FLOAT,0},{"lost",DIR_OUT,VT_BOOL,0}};
#undef BOX
static const slot_def_t sd_airfaults[]={{"enable",DIR_IN,VT_BOOL,1},{"supply",DIR_IN,VT_FLOAT,0},{"mixed",DIR_IN,VT_FLOAT,0},
                                      {"ret",DIR_IN,VT_FLOAT,0},{"outdoor",DIR_IN,VT_FLOAT,0},{"supplySP",DIR_IN,VT_FLOAT,0},
                                      {"heat",DIR_IN,VT_FLOAT,0},{"cool",DIR_IN,VT_FLOAT,0},{"damper",DIR_IN,VT_FLOAT,0},
                                      {"econOK",DIR_IN,VT_BOOL,0},{"sensorBad",DIR_IN,VT_BOOL,0},{"mode",DIR_IN,VT_FLOAT,1},
                                      {"reset",DIR_IN,VT_BOOL,0},
                                      {"fanRise",DIR_CONFIG,VT_FLOAT,1},{"supplyErr",DIR_CONFIG,VT_FLOAT,1},
                                      {"mixedErr",DIR_CONFIG,VT_FLOAT,3},{"outdoorErr",DIR_CONFIG,VT_FLOAT,1},
                                      {"minDiff",DIR_CONFIG,VT_FLOAT,6},{"flowErr",DIR_CONFIG,VT_FLOAT,30},
                                      {"follow",DIR_CONFIG,VT_FLOAT,3},{"modeMin",DIR_CONFIG,VT_FLOAT,30},
                                      {"delayMin",DIR_CONFIG,VT_FLOAT,30},{"ignore",DIR_CONFIG,VT_FLOAT,0},
                                      {"sensors",DIR_OUT,VT_BOOL,0},{"coolLeak",DIR_OUT,VT_BOOL,0},{"heatLeak",DIR_OUT,VT_BOOL,0},
                                      {"noHeat",DIR_OUT,VT_BOOL,0},{"noCool",DIR_OUT,VT_BOOL,0},{"both",DIR_OUT,VT_BOOL,0},
                                      {"offSetpoint",DIR_OUT,VT_BOOL,0},{"economizer",DIR_OUT,VT_BOOL,0},
                                      {"any",DIR_OUT,VT_BOOL,0},{"code",DIR_OUT,VT_FLOAT,0}};
static const slot_def_t sd_psychro[] = {{"temp",DIR_IN,VT_FLOAT,0},{"rh",DIR_IN,VT_FLOAT,50},
                                      {"imperial",DIR_CONFIG,VT_BOOL,0},{"altitude",DIR_CONFIG,VT_FLOAT,0},
                                      {"dewPoint",DIR_OUT,VT_FLOAT,0},{"wetBulb",DIR_OUT,VT_FLOAT,0},
                                      {"enthalpy",DIR_OUT,VT_FLOAT,0},{"humRatio",DIR_OUT,VT_FLOAT,0},
                                      {"density",DIR_OUT,VT_FLOAT,0},{"fault",DIR_OUT,VT_BOOL,0}};
// CurveFit: 15-point piecewise-linear lookup. Fill the first nPts (x,y) breakpoints
// with x ascending; out interpolates in between and clamps past the ends. Defaults to
// a 2-point 0..100 identity line; raise nPts and set more points to shape the curve.
static const slot_def_t sd_curve[] = {{"in",DIR_IN,VT_FLOAT,0},{"out",DIR_OUT,VT_FLOAT,0},{"nPts",DIR_CONFIG,VT_FLOAT,2},
                                      {"x1",DIR_CONFIG,VT_FLOAT,0},  {"y1",DIR_CONFIG,VT_FLOAT,0},
                                      {"x2",DIR_CONFIG,VT_FLOAT,100},{"y2",DIR_CONFIG,VT_FLOAT,100},
                                      {"x3",DIR_CONFIG,VT_FLOAT,0},  {"y3",DIR_CONFIG,VT_FLOAT,0},
                                      {"x4",DIR_CONFIG,VT_FLOAT,0},  {"y4",DIR_CONFIG,VT_FLOAT,0},
                                      {"x5",DIR_CONFIG,VT_FLOAT,0},  {"y5",DIR_CONFIG,VT_FLOAT,0},
                                      {"x6",DIR_CONFIG,VT_FLOAT,0},  {"y6",DIR_CONFIG,VT_FLOAT,0},
                                      {"x7",DIR_CONFIG,VT_FLOAT,0},  {"y7",DIR_CONFIG,VT_FLOAT,0},
                                      {"x8",DIR_CONFIG,VT_FLOAT,0},  {"y8",DIR_CONFIG,VT_FLOAT,0},
                                      {"x9",DIR_CONFIG,VT_FLOAT,0},  {"y9",DIR_CONFIG,VT_FLOAT,0},
                                      {"x10",DIR_CONFIG,VT_FLOAT,0}, {"y10",DIR_CONFIG,VT_FLOAT,0},
                                      {"x11",DIR_CONFIG,VT_FLOAT,0}, {"y11",DIR_CONFIG,VT_FLOAT,0},
                                      {"x12",DIR_CONFIG,VT_FLOAT,0}, {"y12",DIR_CONFIG,VT_FLOAT,0},
                                      {"x13",DIR_CONFIG,VT_FLOAT,0}, {"y13",DIR_CONFIG,VT_FLOAT,0},
                                      {"x14",DIR_CONFIG,VT_FLOAT,0}, {"y14",DIR_CONFIG,VT_FLOAT,0},
                                      {"x15",DIR_CONFIG,VT_FLOAT,0}, {"y15",DIR_CONFIG,VT_FLOAT,0}};
static const slot_def_t sd_binout[]= {{"pin",DIR_CONFIG,VT_FLOAT,-1},{"boInst",DIR_CONFIG,VT_FLOAT,-1},
                                      {"in1",DIR_IN,VT_BOOL,0},{"en1",DIR_IN,VT_BOOL,1},
                                      {"in5",DIR_IN,VT_BOOL,0},{"en5",DIR_IN,VT_BOOL,1},
                                      {"in16",DIR_IN,VT_BOOL,0},{"en16",DIR_IN,VT_BOOL,1},
                                      {"relinqDef",DIR_CONFIG,VT_BOOL,0},
                                      {"out",DIR_OUT,VT_BOOL,0},{"prio",DIR_OUT,VT_FLOAT,0}};
// Onboard addressable-LED GPIO default: S3 DevKitC-1 = 48. The simulated host keeps 8.
#ifdef ESP_ENGINE_HOST_PORT
#define RGB_DEF_PIN 8
#else
#define RGB_DEF_PIN 48
#endif
static const slot_def_t sd_rgb[]   = {{"pin",DIR_CONFIG,VT_FLOAT,RGB_DEF_PIN},{"num",DIR_CONFIG,VT_FLOAT,1},
                                      {"r",DIR_IN,VT_FLOAT,0},{"g",DIR_IN,VT_FLOAT,0},{"b",DIR_IN,VT_FLOAT,0}};
#ifdef ESP_ENGINE_BOARD_IO
static const slot_def_t sd_uniin[] = {{"ch",DIR_CONFIG,VT_FLOAT,-1},{"sigType",DIR_CONFIG,VT_FLOAT,0},
                                      {"scaleLow",DIR_CONFIG,VT_FLOAT,0},{"scaleHigh",DIR_CONFIG,VT_FLOAT,100},
                                      {"offset",DIR_CONFIG,VT_FLOAT,0},{"aiInst",DIR_CONFIG,VT_FLOAT,-1},
                                      {"units",DIR_CONFIG,VT_FLOAT,62},
                                      {"out",DIR_OUT,VT_FLOAT,0},{"fault",DIR_OUT,VT_BOOL,0}};
static const slot_def_t sd_unict[] = {{"ch",DIR_CONFIG,VT_FLOAT,-1},{"invert",DIR_CONFIG,VT_BOOL,0},
                                      {"biInst",DIR_CONFIG,VT_FLOAT,-1},{"out",DIR_OUT,VT_BOOL,0}};
static const slot_def_t sd_bdao[]  = {{"ch",DIR_CONFIG,VT_FLOAT,-1},{"aoInst",DIR_CONFIG,VT_FLOAT,-1},
                                      {"in1",DIR_IN,VT_FLOAT,0},{"en1",DIR_IN,VT_BOOL,1},
                                      {"in5",DIR_IN,VT_FLOAT,0},{"en5",DIR_IN,VT_BOOL,1},
                                      {"in16",DIR_IN,VT_FLOAT,0},{"en16",DIR_IN,VT_BOOL,1},
                                      {"relinqDef",DIR_CONFIG,VT_FLOAT,0},
                                      {"out",DIR_OUT,VT_FLOAT,0},{"prio",DIR_OUT,VT_FLOAT,0}};
static const slot_def_t sd_bddo[]  = {{"ch",DIR_CONFIG,VT_FLOAT,-1},{"boInst",DIR_CONFIG,VT_FLOAT,-1},
                                      {"in1",DIR_IN,VT_BOOL,0},{"en1",DIR_IN,VT_BOOL,1},
                                      {"in5",DIR_IN,VT_BOOL,0},{"en5",DIR_IN,VT_BOOL,1},
                                      {"in16",DIR_IN,VT_BOOL,0},{"en16",DIR_IN,VT_BOOL,1},
                                      {"relinqDef",DIR_CONFIG,VT_BOOL,0},
                                      {"out",DIR_OUT,VT_BOOL,0},{"prio",DIR_OUT,VT_FLOAT,0}};
#endif
static const slot_def_t sd_bacsrv[]= {{"instance",DIR_CONFIG,VT_FLOAT,100},{"port",DIR_CONFIG,VT_FLOAT,47808},
                                      {"vendor",DIR_CONFIG,VT_FLOAT,0},{"enabled",DIR_CONFIG,VT_BOOL,1},
                                      {"online",DIR_OUT,VT_BOOL,0}};
static const slot_def_t sd_bacav[] = {{"inst",DIR_CONFIG,VT_FLOAT,0},
                                      {"in1",DIR_IN,VT_FLOAT,0},{"en1",DIR_IN,VT_BOOL,1},
                                      {"in5",DIR_IN,VT_FLOAT,0},{"en5",DIR_IN,VT_BOOL,1},
                                      {"in16",DIR_IN,VT_FLOAT,0},{"en16",DIR_IN,VT_BOOL,1},
                                      {"relinqDef",DIR_CONFIG,VT_FLOAT,0},
                                      {"out",DIR_OUT,VT_FLOAT,0},{"prio",DIR_OUT,VT_FLOAT,0},
                                      {"units",DIR_CONFIG,VT_FLOAT,62}};
static const slot_def_t sd_bacbv[] = {{"inst",DIR_CONFIG,VT_FLOAT,0},
                                      {"in1",DIR_IN,VT_BOOL,0},{"en1",DIR_IN,VT_BOOL,1},
                                      {"in5",DIR_IN,VT_BOOL,0},{"en5",DIR_IN,VT_BOOL,1},
                                      {"in16",DIR_IN,VT_BOOL,0},{"en16",DIR_IN,VT_BOOL,1},
                                      {"relinqDef",DIR_CONFIG,VT_BOOL,0},
                                      {"out",DIR_OUT,VT_BOOL,0},{"prio",DIR_OUT,VT_FLOAT,0}};
// Network data sharing (v1.6.0). Peer is addressed by IPv4 octets (0-255) +
// remote object id + remote slot index; config stays numeric (no string slots).
// KEEP ip1..periodMs at slots 0..6 (net_remote.c reads them by those indices).
static const slot_def_t sd_super[] = {{"inst",DIR_CONFIG,VT_FLOAT,0},{"binary",DIR_CONFIG,VT_BOOL,0},
                                      {"timeoutMin",DIR_CONFIG,VT_FLOAT,15},{"fallback",DIR_CONFIG,VT_FLOAT,1},
                                      {"afterMin",DIR_CONFIG,VT_FLOAT,120},{"afterHours",DIR_IN,VT_BOOL,0},
                                      {"mode",DIR_OUT,VT_FLOAT,1},{"occupied",DIR_OUT,VT_BOOL,1},{"run",DIR_OUT,VT_BOOL,1},
                                      {"warmUp",DIR_OUT,VT_BOOL,0},{"coolDown",DIR_OUT,VT_BOOL,0},{"fault",DIR_OUT,VT_BOOL,0}};
static const slot_def_t sd_remotein[] = {{"ip1",DIR_CONFIG,VT_FLOAT,0},{"ip2",DIR_CONFIG,VT_FLOAT,0},
                                      {"ip3",DIR_CONFIG,VT_FLOAT,0},{"ip4",DIR_CONFIG,VT_FLOAT,0},
                                      {"remId",DIR_CONFIG,VT_FLOAT,-1},{"remIdx",DIR_CONFIG,VT_FLOAT,-1},
                                      {"pollMs",DIR_CONFIG,VT_FLOAT,1000},
                                      {"out",DIR_OUT,VT_FLOAT,0},{"online",DIR_OUT,VT_BOOL,0}};
static const slot_def_t sd_remoteout[]= {{"ip1",DIR_CONFIG,VT_FLOAT,0},{"ip2",DIR_CONFIG,VT_FLOAT,0},
                                      {"ip3",DIR_CONFIG,VT_FLOAT,0},{"ip4",DIR_CONFIG,VT_FLOAT,0},
                                      {"remId",DIR_CONFIG,VT_FLOAT,-1},{"remIdx",DIR_CONFIG,VT_FLOAT,-1},
                                      {"writeMs",DIR_CONFIG,VT_FLOAT,1000},
                                      {"in",DIR_IN,VT_FLOAT,0},{"enable",DIR_IN,VT_BOOL,1},
                                      {"online",DIR_OUT,VT_BOOL,0}};
// Binary variants: config slots identical to the analog ones (net_remote reads
// idx 0..6 the same way); only the data slot differs (out/in are BOOL).
static const slot_def_t sd_remotein_b[]= {{"ip1",DIR_CONFIG,VT_FLOAT,0},{"ip2",DIR_CONFIG,VT_FLOAT,0},
                                      {"ip3",DIR_CONFIG,VT_FLOAT,0},{"ip4",DIR_CONFIG,VT_FLOAT,0},
                                      {"remId",DIR_CONFIG,VT_FLOAT,-1},{"remIdx",DIR_CONFIG,VT_FLOAT,-1},
                                      {"pollMs",DIR_CONFIG,VT_FLOAT,1000},
                                      {"out",DIR_OUT,VT_BOOL,0},{"online",DIR_OUT,VT_BOOL,0}};
static const slot_def_t sd_remoteout_b[]={{"ip1",DIR_CONFIG,VT_FLOAT,0},{"ip2",DIR_CONFIG,VT_FLOAT,0},
                                      {"ip3",DIR_CONFIG,VT_FLOAT,0},{"ip4",DIR_CONFIG,VT_FLOAT,0},
                                      {"remId",DIR_CONFIG,VT_FLOAT,-1},{"remIdx",DIR_CONFIG,VT_FLOAT,-1},
                                      {"writeMs",DIR_CONFIG,VT_FLOAT,1000},
                                      {"in",DIR_IN,VT_BOOL,0},{"enable",DIR_IN,VT_BOOL,1},
                                      {"online",DIR_OUT,VT_BOOL,0}};

// --------------------------------------------------------------------------
// type table (index == persisted-by-name; order only matters locally)
// --------------------------------------------------------------------------
static const obj_type_t TYPES[] = {
    {"BinaryInput",  CAT_INPUT,   5, sd_binin,  ev_binin,  bd_binin,  NULL  },
    {"AnalogInput",  CAT_INPUT,   4, sd_anain,  ev_anain,  bd_anain,  NULL  },
    {"RemoteAnalogInput",  CAT_INPUT, 9, sd_remotein, ev_remotein, NULL,   NULL  },
    {"RemoteBinaryInput", CAT_INPUT, 9, sd_remotein_b, ev_remotein_b, NULL, NULL },
    // -- Math --
    {"Add",          CAT_CONTROL, 3, sd_add2,   ev_add,    NULL,      NULL  },
    {"Subtract",     CAT_CONTROL, 3, sd_add2,   ev_sub,    NULL,      NULL  },
    {"Multiply",     CAT_CONTROL, 3, sd_add2,   ev_mul,    NULL,      NULL  },
    {"Divide",       CAT_CONTROL, 3, sd_add2,   ev_div,    NULL,      NULL  },
    {"Minimum",      CAT_CONTROL, 3, sd_add2,   ev_min,    NULL,      NULL  },
    {"Maximum",      CAT_CONTROL, 3, sd_add2,   ev_max,    NULL,      NULL  },
    {"Average",      CAT_CONTROL, 3, sd_add2,   ev_avg,    NULL,      NULL  },
    {"AbsValue",     CAT_CONTROL, 2, sd_math1,  ev_abs,    NULL,      NULL  },
    {"Negative",     CAT_CONTROL, 2, sd_math1,  ev_neg,    NULL,      NULL  },
    // -- Logic & compare --
    {"And",          CAT_CONTROL, 3, sd_gate2,  ev_and,    NULL,      NULL  },
    {"Or",           CAT_CONTROL, 3, sd_gate2,  ev_or,     NULL,      NULL  },
    {"Xor",          CAT_CONTROL, 3, sd_gate2,  ev_xor,    NULL,      NULL  },
    {"Not",          CAT_CONTROL, 2, sd_not,    ev_not,    NULL,      NULL  },
    {"Equal",        CAT_CONTROL, 3, sd_cmp,    ev_eq,     NULL,      NULL  },
    {"NotEqual",     CAT_CONTROL, 3, sd_cmp,    ev_neq,    NULL,      NULL  },
    {"GreaterThan",  CAT_CONTROL, 3, sd_cmp,    ev_gt,     NULL,      NULL  },
    {"GreaterThanEqual",CAT_CONTROL,3,sd_cmp,   ev_gte,    NULL,      NULL  },
    {"LessThan",     CAT_CONTROL, 3, sd_cmp,    ev_lt,     NULL,      NULL  },
    {"LessThanEqual",CAT_CONTROL, 3, sd_cmp,    ev_lte,    NULL,      NULL  },
    // -- Timers & latches --
    {"OnDelay",      CAT_CONTROL, 3, sd_delay,  ev_ondelay, NULL,     NULL  },
    {"OffDelay",     CAT_CONTROL, 3, sd_delay,  ev_offdelay,NULL,     NULL  },
    {"OneShot",      CAT_CONTROL, 3, sd_oneshot,ev_oneshot, NULL,     NULL  },
    {"SRLatch",      CAT_CONTROL, 3, sd_srlatch,ev_srlatch, NULL,     NULL  },
    {"Counter",      CAT_CONTROL, 3, sd_counter,ev_counter, NULL,     NULL  },
    // -- Selectors & switches --
    {"NumericSwitch",CAT_CONTROL, 4, sd_numsw,  ev_numsw,  NULL,      NULL  },
    {"BooleanSwitch",CAT_CONTROL, 4, sd_boolsw, ev_boolsw, NULL,      NULL  },
    {"Select",       CAT_CONTROL, 6, sd_select, ev_select, NULL,      NULL  },
    {"Hysteresis",   CAT_CONTROL, 4, sd_hyst,   ev_hyst,   NULL,      NULL  },
    // -- Setpoint & HVAC --
    {"Reset",        CAT_CONTROL, 6, sd_reset,  ev_reset,  NULL,      NULL  },
    {"Tstat",        CAT_CONTROL, 5, sd_tstat,  ev_tstat,  NULL,      NULL  },
    {"SequenceLinear",CAT_CONTROL,8, sd_seqlin, ev_seqlin, NULL,      NULL  },
    {"CurveFit",     CAT_CONTROL,33, sd_curve,  ev_curve,  NULL,      NULL  },
    {"Psychrometric",CAT_CONTROL,10, sd_psychro,ev_psychro,NULL,      NULL  },
    {"Ventilation",  CAT_CONTROL,20, sd_vent,   ev_vent,   NULL,      NULL  },
    {"ZoneRequests", CAT_CONTROL,15, sd_zonereq,ev_zonereq,NULL,      NULL  },
    {"RequestTotal", CAT_CONTROL,19, sd_reqtotal,ev_reqtotal,NULL,    NULL  },
    {"TrimRespond",  CAT_CONTROL,12, sd_trim,   ev_trim,   NULL,      NULL  },
    {"AirFaults",    CAT_CONTROL,33, sd_airfaults,ev_airfaults,NULL,  NULL  },
    // -- Loop & dynamics (kept) --
    {"PID",          CAT_CONTROL, 9, sd_pid,    ev_pid,    NULL,      NULL  },
    {"Multivibrator",CAT_CONTROL, 4, sd_mv,     ev_mv,     NULL,      NULL  },
    {"Ramp",         CAT_CONTROL, 6, sd_ramp,   ev_ramp,   NULL,      NULL  },
    {"RateLimiter",  CAT_CONTROL, 3, sd_rl,     ev_rl,     NULL,      NULL  },
    {"Formula",      CAT_CONTROL, 9, sd_formula,ev_formula,bd_formula,ub_formula},
    {"BinaryOutput", CAT_OUTPUT, 11, sd_binout, ev_binout, bd_binout, NULL  },
    {"RgbLed",       CAT_OUTPUT,  5, sd_rgb,    ev_rgb,    bd_rgb,    ub_rgb},
    {"AnalogOutput", CAT_OUTPUT, 12, sd_anaout, ev_anaout, NULL,      NULL     },
#ifdef ESP_ENGINE_BOARD_IO
    {"UniversalInput",     CAT_INPUT,   9, sd_uniin, ev_uniin, NULL, NULL },
    {"UniversalContact",   CAT_INPUT,   4, sd_unict, ev_unict, NULL, NULL },
    {"BoardAnalogOutput",  CAT_OUTPUT, 11, sd_bdao,  ev_bdao,  NULL, NULL },
    {"BoardBinaryOutput",  CAT_OUTPUT, 11, sd_bddo,  ev_bddo,  NULL, NULL },
#endif
    {"Supervisor",   CAT_INPUT,  12, sd_super,  ev_super,  NULL,      NULL  },
    {"BACnetServer", CAT_OUTPUT,  5, sd_bacsrv, ev_bacsrv, NULL,      NULL  },
    {"BACnetAV",     CAT_OUTPUT, 11, sd_bacav,  ev_bacav,  NULL,      NULL  },
    {"BACnetBV",     CAT_OUTPUT, 10, sd_bacbv,  ev_bacbv,  NULL,      NULL  },
    {"RemoteAnalogOutput", CAT_OUTPUT, 10, sd_remoteout, ev_remoteout, NULL, NULL },
    {"RemoteBinaryOutput", CAT_OUTPUT, 10, sd_remoteout_b, ev_remoteout_b, NULL, NULL },
};
#define NTYPES ((int)(sizeof(TYPES)/sizeof(TYPES[0])))

int               obj_type_count(void)      { return NTYPES; }
const obj_type_t *obj_type(int idx)         { return (idx >= 0 && idx < NTYPES) ? &TYPES[idx] : NULL; }

// Scripts: the compiled code is shared, o->hw holds the variables of this object.
static esp_err_t bd_script(obj_inst_t *o) {
    if (!o->hw) o->hw = script_new(o->script->prog);
    return o->hw ? ESP_OK : ESP_ERR_NO_MEM;
}
static void ub_script(obj_inst_t *o) { script_delete(o->hw); o->hw = NULL; }
static void ev_script(obj_inst_t *o, float dt) {
    if (o->hw) script_run(o->hw, o->slots, dt);
    else o->slots[o->script->type.slot_count - 1].v.b = true;      // out of memory: fault
}
void script_def_init(script_def_t *d) {
    int n; const slot_def_t *s = script_slots(d->prog, &n);
    d->type = (obj_type_t){ d->name, CAT_CONTROL, (uint8_t)n, s, ev_script, bd_script, ub_script };
}
const obj_type_t *obj_type_of(const obj_inst_t *o) { return o->type == OBJ_TYPE_SCRIPT ? &o->script->type : obj_type(o->type); }
// A script may name one of its own slots "pin"; that is not a GPIO.
int pin_slot(const obj_type_t *t) { return t && t->eval != ev_script ? slot_index(t, "pin") : -1; }

int obj_type_index(const char *name) {
    if (!name) return -1;
    for (int i = 0; i < NTYPES; i++) if (strcmp(TYPES[i].name, name) == 0) return i;
    // back-compat: RemoteInput/RemoteOutput were renamed to RemoteAnalog* in v1.6
    if (!strcmp(name, "RemoteInput"))  return obj_type_index("RemoteAnalogInput");
    if (!strcmp(name, "RemoteOutput")) return obj_type_index("RemoteAnalogOutput");
    return -1;
}
int slot_index(const obj_type_t *t, const char *name) {
    if (!t || !name) return -1;
    for (int i = 0; i < t->slot_count; i++) if (strcmp(t->slots[i].name, name) == 0) return i;
    // back-compat: the Multivibrator output was once named "q" (now "out")
    if (!strcmp(t->name, "Multivibrator") && !strcmp(name, "q")) return slot_index(t, "out");
    return -1;
}

void objects_init(void) { adc_ensure(); }

esp_err_t objects_bind(program_t *p) {
    esp_err_t first = ESP_OK;
    for (uint16_t i = 0; i < p->obj_count; i++) {
        const obj_type_t *t = obj_type_of(&p->objs[i]);
        if (t && t->bind) {
            esp_err_t e = t->bind(&p->objs[i]);
            if (e != ESP_OK) {
                ESP_LOGW(TAG, "bind failed for '%s' (%s): %s", p->objs[i].name, t->name, esp_err_to_name(e));
                if (first == ESP_OK) first = e;
            }
        }
    }
    return first;
}
void objects_unbind(program_t *p) {
    for (uint16_t i = 0; i < p->obj_count; i++) {
        const obj_type_t *t = obj_type_of(&p->objs[i]);
        if (t && t->unbind) t->unbind(&p->objs[i]);
    }
}

static bool output_in_use(const program_t *np, uint8_t type, int addr) {
    for (uint16_t i = 0; i < np->obj_count; i++)
        if (np->objs[i].type == type && whole(np->objs[i].slots[0].v.f) == addr) return true;
    return false;
}
void objects_release_output(const obj_inst_t *o, const program_t *np) {
    if (o->type == OBJ_TYPE_SCRIPT) return;
    const char *n = TYPES[o->type].name;
    int addr = whole(o->slots[0].v.f);          // pin or board channel: slot 0 of every output
    if (!strcmp(n, "BinaryOutput")) {
        // the pin may also have been given to another object type
        for (uint16_t i = 0; i < np->obj_count; i++) {
            int ps = pin_slot(obj_type_of(&np->objs[i]));
            if (ps >= 0 && whole(np->objs[i].slots[ps].v.f) == addr) return;
        }
        if (addr >= 0) gpio_set_level(addr, 0);
    }
#ifdef ESP_ENGINE_BOARD_IO
    else if (!strcmp(n, "BoardAnalogOutput")) { if (addr > 0 && !output_in_use(np, o->type, addr)) board_ao_write(addr, 0); }
    else if (!strcmp(n, "BoardBinaryOutput")) { if (addr > 0 && !output_in_use(np, o->type, addr)) board_do_write(addr, false); }
#else
    (void)output_in_use;
#endif
}
