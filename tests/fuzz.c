// Throws broken input at the code that reads data from the network, with memory checks:
//   FUZZ_BACNET  a UDP packet for BACnet/IP: link, network and application layer, real object store
//   FUZZ_ENGINE  a JSON request for the engine: programs, live updates, edits, slots, scripts
//   FUZZ_SCRIPT  the source of a script, compiled and then run; and of a formula
// Built and run by tests/fuzz.sh with clang's libFuzzer.
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifdef FUZZ_BACNET
#include "bacnet_apdu.h"
#include "bacnet_bvlc.h"
#include "bacnet_npdu.h"
#include "bacnet_objects.h"
#include <assert.h>
static bacnet_cov_sub_t s_sub; static int s_n;
static int subscribe(uint32_t a, uint16_t p, const bacnet_cov_sub_t *s) { (void)a; (void)p; s_sub = *s; s_n = 16; return s->lifetime_s & 1; }
static bool sub_at(int i, bacnet_cov_sub_view_t *o) {
    if (i >= s_n) return false;
    memset(o, 0, sizeof *o);
    o->process_id = s_sub.process_id; o->obj_type = s_sub.obj_type; o->obj_inst = s_sub.obj_inst;
    o->confirmed = s_sub.confirmed; o->time_remaining = s_sub.lifetime_s; o->has_increment = true;
    return true;
}
int LLVMFuzzerTestOneInput(const uint8_t *d, size_t n) {
    static const bacnet_cov_io_t cov = { .subscribe = subscribe };
    static bacnet_device_info_t dev = { .device_instance = 260001, .device_name = "ESP_Engine", .vendor_id = 999, .max_apdu = 1476,
                                        .segmentation = BACNET_SEGMENTATION_NONE, .cov_sub_at = sub_at };
    static bacnet_runtime_t rt = { .cov = &cov };
    if (n < 1) return 0;
    rt.dm_password = d[0] & 1 ? "secret" : ""; rt.reinit_request = false; rt.comms_state = d[0] & 2 ? BACNET_COMMS_DISABLED : BACNET_COMMS_ENABLED;
    size_t cap = d[0] & 4 ? 1476 : 480;
    uint8_t *in = malloc(n - 1 ? n - 1 : 1), *out = malloc(cap);          // exact sizes: one byte too far is found
    memcpy(in, d + 1, n - 1);
    bvlc_decoded_t bv; npdu_decoded_t nd;
    const uint8_t *apdu = in; uint16_t len = (uint16_t)(n - 1);
    if (d[0] & 8) {
        if (bvlc_decode(in, n - 1, &bv) || !bv.npdu || npdu_decode(bv.npdu, bv.npdu_len, &nd) || !nd.apdu) { free(in); free(out); return 0; }
        apdu = nd.apdu; len = nd.apdu_len;
    }
    int r = bacnet_apdu_process(apdu, len, &dev, bacnet_objects_io(), &rt, out, (uint16_t)cap);
    assert(r <= (int)cap);
    if (rt.dm_password[0] == 0) assert(!rt.reinit_request && !(rt.comms_state != BACNET_COMMS_ENABLED && !(d[0] & 2)));   // no password, no restart and no silence
    free(in); free(out);
    return 0;
}
#endif

#ifdef FUZZ_ENGINE
#include <stdio.h>
#include "cJSON.h"
void *sim_alloc(size_t n); const char *sim_call(char *json);
static void call(const char *a, const uint8_t *d, size_t n, const char *z) {
    char *s = sim_alloc(strlen(a) + n + strlen(z) + 1);
    strcpy(s, a); memcpy(s + strlen(a), d, n); strcpy(s + strlen(a) + n, z);
    sim_call(s);
}
// Whatever came in, the page must be able to read what goes out.
static void readable(const char *cmd) {
    char *s = sim_alloc(strlen(cmd) + 1); strcpy(s, cmd);
    const char *r = sim_call(s);
    cJSON *j = cJSON_Parse(r);
    if (!j) { fprintf(stderr, "Assertion: not JSON after %s: %.300s\n", cmd, r); abort(); }
    cJSON_Delete(j);
}
int LLVMFuzzerTestOneInput(const uint8_t *d, size_t n) {
    static const char *op[] = { "apply\",\"program", "update\",\"rev\":-1,\"program", "edit\",\"body", "script\",\"body", "event\",\"x", "expr\",\"x" };
    static int first = 1;
    if (first) { first = 0; call("{\"cmd\":\"init\"}", d, 0, ""); }
    if (n < 1) return 0;
    char a[64] = "{\"cmd\":\""; strcat(a, op[d[0] % 6]); strcat(a, "\":");
    if (d[0] % 6 < 4) call(a, d + 1, n - 1, "}");
    else { size_t k = n > 2 && d[1] == '{' ? 2 : 1; strcpy(a, d[0] % 6 == 4 ? "{\"cmd\":\"event\"," : "{\"cmd\":\"expr\","); call(a, d + k, n - k, ""); }
    call("{\"cmd\":\"step\",\"seconds\":0.2}", d, 0, ""); readable("{\"cmd\":\"program\"}"); readable("{\"cmd\":\"live\"}"); readable("{\"cmd\":\"exec\"}"); readable("{\"cmd\":\"scripts\"}");
    return 0;
}
#endif

#ifdef FUZZ_SCRIPT
#include "script.h"
#include "expr.h"
void *sim_alloc(size_t n); const char *sim_call(char *json);
int LLVMFuzzerTestOneInput(const uint8_t *d, size_t n) {
    static const char hex[] = "0123456789abcdef";
    if (n > 4000) return 0;
    char *s = sim_alloc(n * 6 + 1200), *p = s;                            // as JSON text, so that any byte arrives
#define TEXT() for (size_t i = 0; i < n; i++) { if (!d[i]) continue; p += 6; p[-6] = '\\'; p[-5] = 'u'; p[-4] = p[-3] = '0'; p[-2] = hex[d[i] >> 4]; p[-1] = hex[d[i] & 15]; }
    p = stpcpy(p, "{\"cmd\":\"run\",\"duration\":1,\"every\":1,\"watch\":[],\"program\":{\"scan_ms\":100,\"scripts\":[{\"name\":\"F\",\"src\":\"");
    TEXT(); p = stpcpy(p, "\"}],\"objects\":[{\"id\":1,\"type\":\"Script:F\",\"name\":\"a\",\"x\":0,\"y\":0,\"slots\":{}}],\"links\":[]}}");
    sim_call(s);
    if (n < 200) {
        p = s = sim_alloc(n * 6 + 1200);
        p = stpcpy(p, "{\"cmd\":\"run\",\"duration\":1,\"every\":1,\"watch\":[],\"program\":{\"scan_ms\":100,\"objects\":[{\"id\":1,\"type\":\"Formula\",\"name\":\"a\",\"x\":0,\"y\":0,\"slots\":{},\"expr\":\"");
        TEXT(); p = stpcpy(p, "\"}],\"links\":[]}}");
        sim_call(s);
    }
    return 0;
}
#endif
