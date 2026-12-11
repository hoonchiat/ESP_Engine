// net_remote.h - cross-device data sharing (v1.6.0).
//
// Lets this unit READ a slot value from, and WRITE a slot value to, another
// ESP_Engine unit on the same LAN. Two wiresheet objects use it:
//   - RemoteInput  : out  <- peer's <id>.<slot>   (persistent WS subscribe to the
//                                                   peer's /ws live stream)
//   - RemoteOutput : in   -> peer's <id>.<slot>   (keep-alive POST /api/slot, gated
//                                                   by enable; on change + slow refresh)
// Peers are addressed by IPv4 (stored as four numeric config slots). The transport
// is a persistent WebSocket client per peer (one socket, pushed ~4 Hz) rather than
// per-second HTTP polling, which removes the socket-pool churn/flapping that poll
// caused; a slow keep-alive HTTP GET is the fallback for a config slot the stream
// omits or while the WS link is down. All network I/O runs on a CORE_NET task and
// the WS clients' own tasks, so the real-time scan never blocks. Peer discovery is
// mDNS (_espengine._tcp) merged with a manual, NVS-persisted IP list that both the
// wiresheet and the dashboard share.
#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "engine.h"   // program_t

#ifdef __cplusplus
extern "C" {
#endif

// Start the manual-peer store (NVS) + the background fetch/write task. Call once
// at boot, after Wi-Fi is up.
void net_remote_init(void);

// Snapshot the RemoteInput read-targets and RemoteOutput write-targets out of a
// program. Called by the engine on apply / clear / live-edit WHILE HOLDING the
// engine lock; copies parameters into internal tables and does no network I/O
// (so it can't deadlock and never touches a freed program).
void net_remote_apply_from_program(program_t *p);

// eval hooks, called from objects.c during the scan (under the engine lock):
//   read  : latest cached value + reachability for a RemoteInput (by local id)
//   write : publish the desired value/enable for a RemoteOutput (by local id)
void net_remote_read(uint16_t local_id, float *v, bool *online);
bool net_remote_set_write(uint16_t local_id, float v, bool enable);   // returns current write reachability

// GET /api/peers payload: discovered (mDNS) + saved-manual units as a JSON array
// [{ "ip","name","chip","ver","source":"mdns"|"manual" }]. Caller frees.
char *net_remote_peers_json(void);

// Manual-peer list (NVS, shared by the control-engine and dashboard pickers).
esp_err_t net_remote_manual_add(const char *ip, const char *name);
esp_err_t net_remote_manual_del(const char *ip);

// Dashboard peer-subscriptions (Phase 2). The dashboard POSTs the peer slots its
// widgets need; this unit subscribes to those peers (WS) and re-emits their values
// on its OWN /ws as id:-2 elements, so the browser reads them same-origin instead
// of polling peers cross-origin. Writes relay through net_remote_relay_write.
void  net_remote_set_subs(const char *json);       // body {"subs":[{ip,id,idx}...]} or bare array
char *net_remote_subs_live_json(void);             // ,{"id":-2,...} fragment for the /ws frame; caller frees
bool  net_remote_relay_write(const uint8_t ip[4], int id, int idx, float v);

#ifdef __cplusplus
}
#endif
