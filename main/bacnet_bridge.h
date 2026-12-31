// bacnet_bridge.h - BACnet/IP server glue + control-engine publish bridge.
//
// Runs the ported pure-C BACnet stack on ESP_Engine's existing Wi-Fi station.
// The BACnetServer wiresheet object configures it; the engine publishes values
// into AI/AV/BI/BO/BV points that other BACnet systems can read.
#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"  // esp_err_t
#include "engine.h"   // program_t

#ifdef __cplusplus
extern "C" {
#endif

// Call once at startup (after wifi_manager_init). Inits the object store and a
// manager task; the server stays off until a BACnetServer object enables it.
void bacnet_bridge_init(void);

// Set the desired server config; the manager task (re)starts/stops to match.
void bacnet_bridge_apply(const char *name, uint32_t instance,
                         uint16_t port, uint16_t vendor, bool enabled);

// Scan a program for a BACnetServer object and apply it (or stop if absent).
// (Also pushes per-point engineering Units via bacnet_bridge_apply_units_from_program.)
void bacnet_bridge_apply_from_program(program_t *p);

// Push each AnalogInput/AnalogOutput/BACnetAV object's configured engineering Units
// (BACnet property 117) into the object store. Called from apply_from_program on every
// program apply; exposed for host tests. Analog points not mapped by the program are
// reset to the default (degrees-Celsius).
void bacnet_bridge_apply_units_from_program(program_t *p);

// Publish an engine value to a BACnet point (no-op if inst outside 0..7).
void bacnet_pub_ai(int inst, float v);
void bacnet_pub_av(int inst, float v);
void bacnet_pub_bi(int inst, bool b);
void bacnet_pub_bo(int inst, bool b);
void bacnet_pub_bv(int inst, bool b);
void bacnet_pub_ao(int inst, float v);   // AO: inst 0-1 (two DAC channels)

// Read a value point's Present_Value (e.g. written by a BACnet client).
bool bacnet_read_av(int inst, float *v);
bool bacnet_read_bv(int inst, float *v);

// Commandable points the control engine can drive through the 16-level priority
// array. AV/BV/BO take inst 0..7; AO takes inst 0..1 (two DAC channels). MSV (0..7) holds
// the mode a supervisor writes; the engine sets only its Relinquish_Default.
typedef enum { BAC_PT_AV = 0, BAC_PT_BV, BAC_PT_BO, BAC_PT_AO, BAC_PT_MSV } bac_pt_t;

// Command a priority slot (prio 1..16); relinquish=true nulls it. No-op on a bad
// point/instance/priority.
void bacnet_cmd(bac_pt_t pt, int inst, int prio, float value, bool relinquish);

// Set the point's Relinquish_Default (the fallback when all slots are null).
void bacnet_relinquish_default(bac_pt_t pt, int inst, float value);

// Effective value after priority arbitration; false on a bad point/instance.
bool bacnet_effective_pt(bac_pt_t pt, int inst, float *v);

// Active priority (1..16) currently driving the point, or 0 if relinquished.
int  bacnet_active_priority(bac_pt_t pt, int inst);

// Present_Value writes and releases accepted from the network so far; it only ever counts up.
uint32_t bacnet_client_writes(bac_pt_t pt, int inst);

bool bacnet_bridge_running(void);

// Device-management password for DeviceCommunicationControl / ReinitializeDevice.
// When empty, those services are accepted as before (fail-open); when set, a
// request must carry the matching password. Persisted in NVS.
esp_err_t bacnet_bridge_set_dm_password(const char *pw);
bool      bacnet_bridge_has_dm_password(void);

// Fill status for the UI/console. Any out pointer may be NULL.
void bacnet_bridge_status(char *ip, size_t iplen, uint16_t *port,
                          uint32_t *instance, int *objects, const char **name);

#ifdef __cplusplus
}
#endif
