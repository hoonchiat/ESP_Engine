/*
 * bacnet_objects — the device's object store (37 objects) and the
 * bacnet_object_io_t vtable the APDU layer reads/writes through.
 *
 * Pure C, host-testable. Holds 4 each of AI, AO, AV, BI, BO, BV, MSI, MSO, MSV
 * (36 application objects; the Device object is synthesised by bacnet_apdu from
 * the device-info struct + this store's object list). Present_Value is carried
 * as a float across classes; outputs (AO/BO/MSO) are commandable (16-level
 * priority array + Relinquish_Default), values (AV/BV/MSV) are plain-writable,
 * inputs (AI/BI/MSI) are read-only unless Out_Of_Service is set.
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

#define BACNET_OBJ_PER_TYPE  8       /* instances 0..7 of each class */

/* Initialise all 36 application objects to defaults (idempotent). */
void bacnet_objects_init(void);

/* The vtable the APDU layer uses. Valid after bacnet_objects_init(). */
const bacnet_object_io_t *bacnet_objects_io(void);

/* Simulation / firmware hook: force a point's Present_Value (used to drive
 * inputs from a sensor, or to seed values) and mark it valid. Ignored for an
 * unknown object. */
void bacnet_objects_sim_set(uint16_t type, uint32_t instance, float value);

/* Read the effective Present_Value (after priority resolution for outputs).
 * Returns false for an unknown object. */
bool bacnet_objects_effective(uint16_t type, uint32_t instance, float *out);

/* Output-change observer: invoked whenever an output object (AO/BO/MSO) is
 * commanded and its effective Present_Value is refreshed, so firmware can drive
 * real hardware from a commandable point. The pure core stays hardware-
 * agnostic; the ESP/firmware layer registers the callback. Pass NULL to clear.
 * `effective` is the resolved Present_Value after priority arbitration. */
typedef void (*bacnet_output_observer_t)(uint16_t type, uint32_t instance, float effective);
void bacnet_objects_set_output_observer(bacnet_output_observer_t cb);

#ifdef __cplusplus
}
#endif

#endif /* BACNET_OBJECTS_H */
