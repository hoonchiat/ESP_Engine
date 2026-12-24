/*
 * bacnet_objects — the device's object store and the
 * bacnet_object_io_t vtable the APDU layer reads/writes through.
 *
 * Pure C, host-testable. Holds AI, AO, AV, BI, BO and BV (counts below;
 * no multistate objects). The Device object is synthesised
 * by bacnet_apdu from the device-info struct + this store's object list.
 * Present_Value is carried as a float across classes; the outputs (AO/BO) and
 * the Analog/Binary Value objects (AV/BV) are commandable (16-level priority
 * array + Relinquish_Default), and the inputs (AI/BI) are read-only unless
 * Out_Of_Service is set.
 *
 * Backing is an in-RAM simulated point store (default build): writes to outputs
 * and values are reflected on read, and inputs can be driven with
 * bacnet_objects_sim_set() so the whole server is exercisable with no wiring.
 */
#ifndef BACNET_OBJECTS_H
#define BACNET_OBJECTS_H

#include "bacnet_apdu.h"      /* bacnet_object_io_t, BACNET_OBJ_* */

#ifdef __cplusplus
extern "C" {
#endif

/* Instances of each class (0..n-1). A build with the 16 UI / 8 AO board points has more. */
#ifdef ESP_ENGINE_BOARD_IO
#define BACNET_N_INPUTS  16          /* AI and BI */
#define BACNET_N_AO      8
#else
#define BACNET_N_INPUTS  8
#define BACNET_N_AO      2           /* the ESP32's two DAC channels */
#endif
#define BACNET_N_OTHER   8           /* AV, BO and BV */
#define BACNET_N_OBJS    (2 * BACNET_N_INPUTS + BACNET_N_AO + 3 * BACNET_N_OTHER)

/* Initialise all application objects to defaults (idempotent). */
void bacnet_objects_init(void);

/* The vtable the APDU layer uses. Valid after bacnet_objects_init(). */
const bacnet_object_io_t *bacnet_objects_io(void);

/* Simulation / firmware hook: force a point's Present_Value (used to drive
 * inputs from a sensor, or to seed values) and mark it valid. Ignored for an
 * unknown object. */
void bacnet_objects_sim_set(uint16_t type, uint32_t instance, float value);

/* Set an analog object's engineering Units (property 117), an ASHRAE 135
 * EngineeringUnits enum. No-op for a non-analog or unknown object. The bridge
 * pushes per-point units here from the program on apply. */
void bacnet_objects_set_units(uint16_t type, uint32_t instance, uint16_t units);

/* Read the effective Present_Value (after priority resolution for commandables).
 * Returns false for an unknown object. */
bool bacnet_objects_effective(uint16_t type, uint32_t instance, float *out);

/* Command a commandable object's priority slot (prio 1..16); relinquish=true
 * nulls the slot. Returns 0 ok, 1 out-of-range, 2 not-commandable/unknown. */
int bacnet_objects_command(uint16_t type, uint32_t instance, uint8_t prio, float value, bool relinquish);

/* Active priority: the lowest-numbered (highest) non-null slot (1..16) currently
 * driving the effective value, or 0 when relinquished to the default. Writes
 * *prio and returns false only for an unknown object. */
bool bacnet_objects_active_priority(uint16_t type, uint32_t instance, int *prio);

/* Output-change observer: invoked whenever an output object (AO/BO/MSO) is
 * commanded and its effective Present_Value is refreshed, so firmware can drive
 * real hardware from a commandable point. The pure core stays hardware-
 * agnostic; the ESP/firmware layer registers the callback. Pass NULL to clear.
 * `effective` is the resolved Present_Value after priority arbitration. */
typedef void (*bacnet_output_observer_t)(uint16_t type, uint32_t instance, float effective);
void bacnet_objects_set_output_observer(bacnet_output_observer_t cb);

/* COV change-generation: a monotonic counter bumped whenever any object's
 * COV-relevant state (effective Present_Value or Out_Of_Service) changes. The
 * BACnet bridge gates change-of-value detection on it — when the counter is
 * unchanged no point has moved, so the per-subscription scan can be skipped.
 * A single word, read without locking (naturally atomic on the 32-bit MCU). */
uint32_t bacnet_objects_cov_gen(void);

#ifdef __cplusplus
}
#endif

#endif /* BACNET_OBJECTS_H */
