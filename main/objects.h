// objects.h - object-type registry, evaluation, and HW binding.
#pragma once

#include "engine.h"

#ifdef __cplusplus
extern "C" {
#endif

// Type registry
int               obj_type_count(void);
const obj_type_t *obj_type(int idx);
const obj_type_t *obj_type_of(const obj_inst_t *o);          // also for scripts
int               pin_slot(const obj_type_t *t);             // the GPIO setting, -1 if none
void              script_def_init(script_def_t *d);          // fills d->type from d->name and d->prog
int               obj_type_index(const char *name);          // -1 if unknown
int               slot_index(const obj_type_t *t, const char *name); // -1

// One-time init (shared ADC unit, etc.)
void objects_init(void);

// HW lifecycle for a whole program (called by the engine on apply/swap)
esp_err_t objects_bind(program_t *p);     // configure pins/ADC/RMT for every obj
void      objects_unbind(program_t *p);   // release per-object HW handles
// Turn off the physical output `o` was driving, unless an object in np drives it now.
void      objects_release_output(const obj_inst_t *o, const program_t *np);

// Pin capability helpers (used for validation + /api/meta)
bool       pin_is_adc(int pin);
bool       pin_is_dio(int pin);
const int *valid_adc_pins(int *count);
const int *valid_dio_pins(int *count);

#ifdef __cplusplus
}
#endif
