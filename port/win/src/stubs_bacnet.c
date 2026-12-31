// stubs_bacnet.c - no-op stand-ins for the BACnet/IP bridge, linked into the
// headless_engine target (which has no network stack). The full web soft-controller
// links the REAL bacnet_bridge.c + components/bacnet instead, so it must NOT link
// this file (the symbols would collide).
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "engine.h"           // program_t
#include "bacnet_bridge.h"    // bac_pt_t + bacnet_* decls

void bacnet_pub_ai(int inst, float v)            { (void)inst; (void)v; }
void bacnet_pub_bi(int inst, bool b)             { (void)inst; (void)b; }
void bacnet_cmd(bac_pt_t pt, int inst, int prio, float value, bool relinquish) {
    (void)pt; (void)inst; (void)prio; (void)value; (void)relinquish;
}
void bacnet_relinquish_default(bac_pt_t pt, int inst, float value) {
    (void)pt; (void)inst; (void)value;
}
bool bacnet_effective_pt(bac_pt_t pt, int inst, float *v) {
    (void)pt; (void)inst; (void)v;
    return false;   // nothing commanded -> caller falls back to the relinquish default
}
int  bacnet_active_priority(bac_pt_t pt, int inst) { (void)pt; (void)inst; return 0; }
uint32_t bacnet_client_writes(bac_pt_t pt, int inst) { (void)pt; (void)inst; return 0; }
void bacnet_bridge_apply_from_program(program_t *p) { (void)p; }
bool bacnet_bridge_running(void) { return false; }
void bacnet_bridge_status(char *ip, size_t iplen, uint16_t *port,
                          uint32_t *instance, int *objects, const char **name) {
    if (ip && iplen) { strncpy(ip, "0.0.0.0", iplen - 1); ip[iplen - 1] = 0; }
    if (port)     *port = 47808;
    if (instance) *instance = 0;
    if (objects)  *objects = 0;
    if (name)     *name = "ESP_Engine";
}
