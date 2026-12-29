// script.h - the Script object's language: a small C-like language, compiled to
// bytecode once and run by a bounded virtual machine inside the control scan.
//
// No objects, pointers or allocation. A script declares its own slots:
//     input bool Request;  config float Limit = 25;  output bool Fan;
// then start() runs once and loop() once per scan; change() runs before loop() when an
// input or a setting has changed. Every loop has an instruction limit,
// so a script can fail (its outputs go to their defaults) but never stall the scan.
// The language is described in docs/v2/SCRIPT_LANGUAGE.md.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "engine.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SCRIPT_MAX_SRC    8000    // characters
#define SCRIPT_MAX_IN     16      // in_driven holds 16 inputs
#define SCRIPT_MAX_CELLS  1024    // variables, 4 bytes each
#define SCRIPT_MAX_CODE   4096    // instructions
#define SCRIPT_LOOP_OPS   20000   // instructions one start() or loop() may take
#define SCRIPT_SCAN_OPS   100000  // instructions all scripts may take in one scan
#define SCRIPT_LOG        512     // characters of print() output kept

typedef struct script_prog script_prog_t;   // a compiled script (shared by its instances)
typedef struct script_inst script_inst_t;   // the variables of one object

typedef struct { int line, col; char msg[96]; } script_err_t;

script_prog_t *script_compile(const char *src, script_err_t *err);   // NULL + err on failure
void           script_free(script_prog_t *p);
// Slots in wiresheet order: inputs, config, outputs, then the built-in output "fault".
const slot_def_t *script_slots(const script_prog_t *p, int *count);
bool           script_slot_is_int(const script_prog_t *p, int i);
const char    *script_slot_doc(const script_prog_t *p, int i);       // "" if none

script_inst_t *script_new(const script_prog_t *p);
void           script_delete(script_inst_t *s);
void           script_scan_begin(void);                              // once per scan, before the scripts
void           script_run(script_inst_t *s, slot_val_t *slots, float dt_s);
const char    *script_fault(const script_inst_t *s, int *line);      // "" if healthy
int            script_ops(const script_inst_t *s);                   // instructions in the last loop
void           script_log(const script_inst_t *s, char *out, size_t len);

// Variables, for the editor's live view and for "retain".
typedef struct { const char *name; char type; int len; bool retain; } script_var_t;  // type: b i f t; len 0 = not an array
int            script_var_count(const script_prog_t *p);
script_var_t   script_var(const script_prog_t *p, int i);
double         script_get(const script_inst_t *s, int var, int idx);
// Retained values must be set before the first run: start() then sees them.
void           script_set(script_inst_t *s, int var, int idx, double v);

#ifdef __cplusplus
}
#endif
