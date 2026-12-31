// stubs_net.c - no-op stand-ins for the peer net_remote layer, linked while that
// layer is not yet ported (headless_engine, and web_engine through Phase 4a). Phase
// 4b replaces this with the real Winsock esp_http_client / esp_websocket_client
// implementation (net_remote.c), at which point web_engine drops this file.
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "engine.h"           // program_t
#include "net_remote.h"       // net_remote_* decls

void net_remote_init(void) {}
void net_remote_apply_from_program(program_t *p) { (void)p; }
#ifndef ENGINE_SIM                     // the simulator feeds the remote inputs itself (agent/sim/engine_sim.c)
void net_remote_read(uint16_t local_id, float *v, bool *online) {
    (void)local_id;
    if (v) *v = 0.0f;
    if (online) *online = false;
}
#endif
bool net_remote_set_write(uint16_t local_id, float v, bool enable) {
    (void)local_id; (void)v; (void)enable;
    return false;
}
char *net_remote_peers_json(void) { return strdup("[]"); }   // no peers (Phase 4b adds discovery)
esp_err_t net_remote_manual_add(const char *ip, const char *name) { (void)ip; (void)name; return ESP_OK; }
esp_err_t net_remote_manual_del(const char *ip) { (void)ip; return ESP_OK; }
void  net_remote_set_subs(const char *json) { (void)json; }
char *net_remote_subs_live_json(void) { return NULL; }       // no peer-sub fragment to splice
bool  net_remote_relay_write(const uint8_t ip[4], int id, int idx, float v) {
    (void)ip; (void)id; (void)idx; (void)v; return false;
}
