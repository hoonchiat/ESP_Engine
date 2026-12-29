// engine.h - control-engine data model + public API.
//
// A program is a set of objects (function blocks) with named slots, joined by
// links that copy one object's OUT slot into another's IN slot. A scan task
// runs every object once per cycle (default 50 ms) in the order
// inputs -> control -> outputs. Programs persist to NVS and auto-run on boot.
#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ESP_ENGINE_VERSION "2.1.0"   // firmware/app version; surfaced in /api/meta, the UI header, and backups

#define MAX_OBJS     128   // exec[] indices are uint8_t, so 256 is the hard ceiling
#define MAX_LINKS    300
#define MAX_SLOTS    34   // CurveFit needs 33 (in,out,nPts + 15 x/y pairs); keep IN slots at index <16 for in_driven
#define STATE_WORDS  5   // Formula needs 5: last X/Y/Z/W (0..3) + primed (4)
#define OBJ_NAME_LEN 24
#define MAX_SCRIPTS     32
#define SCRIPT_NAME_LEN 24      // with the ending 0
#define MAX_SCRIPT_TEXT 24000   // characters of all scripts together: the program is one flash record
#define MAX_RETAINED    500     // retained values of all objects together
#define OBJ_TYPE_SCRIPT 0xFE    // obj_inst_t.type of every script object

typedef enum { VT_BOOL, VT_FLOAT } val_type_t;
typedef enum { DIR_CONFIG, DIR_IN, DIR_OUT } slot_dir_t;
typedef enum { CAT_INPUT, CAT_CONTROL, CAT_OUTPUT } obj_cat_t;

typedef struct { val_type_t type; union { bool b; float f; } v; } slot_val_t;
// A number slot used as a pin, channel, instance or mode. Any float may arrive over the
// network, and converting one that does not fit is undefined in C. Not a number gives -1.
static inline int whole(float f) { return f >= 2e9f ? 2000000000 : f > -2e9f ? (int)f : -1; }

struct obj_inst;

typedef struct {
    const char *name;
    slot_dir_t  dir;
    val_type_t  type;
    float       def;    // default value (bool uses 0/1)
} slot_def_t;

typedef struct {
    const char       *name;        // "Add"
    obj_cat_t         category;
    uint8_t           slot_count;
    const slot_def_t *slots;
    void (*eval)(struct obj_inst *o, float dt_s);
    esp_err_t (*bind)(struct obj_inst *o);   // optional HW setup on apply
    void (*unbind)(struct obj_inst *o);      // optional HW teardown
} obj_type_t;

// A script of the program (main/script.c). Every script is an object type of its own, named
// "Script:<name>"; any number of objects can use it. Counted by reference, under the engine lock.
typedef struct script_def {
    obj_type_t          type;
    char                name[7 + SCRIPT_NAME_LEN];   // "Script:FanControl"
    char               *src;
    struct script_prog *prog;
    int                 refs;
} script_def_t;

typedef struct obj_inst {
    uint16_t   id;
    uint8_t    type;                 // index into the object-type table
    uint8_t    order;                // tie-break within a category
    char       name[OBJ_NAME_LEN];
    int16_t    x, y;                 // wiresheet position
    slot_val_t slots[MAX_SLOTS];
    float      state[STATE_WORDS];   // runtime scratch (not persisted)
    void      *hw, *hw2;             // runtime HW handles (not persisted)
    int        hw_aux;               // runtime HW aux (e.g. ADC channel)
    uint16_t   in_driven;            // runtime: bitmask of IN slots fed by a link this scan
    char      *expr;                 // Formula source string (heap; persisted in JSON, NOT the struct).
                                     // Lifecycle: strdup'd in parse_object, compiled to RPN in o->hw by
                                     // bd_formula, freed by ub_formula + the apply/add_object error paths.
    script_def_t *script;            // the type, when type == OBJ_TYPE_SCRIPT
} obj_inst_t;

// src_idx/dst_idx: the src/dst object's *array index* (resolved from the ids at
// apply time by build_link_index), so the scan copies a value by direct index
// instead of a find_obj() lookup. 0xFF until resolved / if the endpoint is missing.
typedef struct { uint16_t src_obj, dst_obj; uint8_t src_slot, dst_slot, src_idx, dst_idx; } link_t;

typedef struct {
    obj_inst_t objs[MAX_OBJS];   uint16_t obj_count;
    link_t     links[MAX_LINKS]; uint16_t link_count;
    uint8_t    exec[MAX_OBJS];               // object indices in execution order
    // Scan link index (built by build_link_index via compute_exec on any object/link
    // change): exec_link[] holds link indices grouped by the exec position of each
    // link's destination; exec_link_ofs[k..k+1] bounds the incoming links of the
    // object at exec position k. Lets the scan refresh inputs in O(objects + links)
    // instead of O(objects * links) with a find_obj() per link.
    uint16_t   exec_link[MAX_LINKS];
    uint16_t   exec_link_ofs[MAX_OBJS + 1];
    uint32_t   scan_ms;
    script_def_t *scripts[MAX_SCRIPTS]; uint8_t script_count;
} program_t;

// Lifecycle ---------------------------------------------------------------
void      engine_init(void);                 // load from NVS + start scan task

// Program management ------------------------------------------------------
// Parse JSON, validate, persist to NVS, and hot-swap the running program.
// On failure, writes a human-readable reason into err (if err != NULL).
esp_err_t engine_apply_json(const char *json, size_t len, char *err, size_t errlen);
// Same JSON and checks, but the engine keeps running: every object whose id and type
// are unchanged keeps its timers, integrals, latches, output values and hardware
// handle. rev is the "rev" the caller read from engine_program_json(); if the program
// has changed since, nothing is applied and ESP_ERR_INVALID_STATE comes back (-1 = no
// check).
esp_err_t engine_update_json(const char *json, size_t len, long long rev, char *err, size_t errlen);
uint32_t  engine_rev(void);
esp_err_t engine_clear(void);                // empty program + persist

// Live-edit one slot on the running program (no reprogram); re-binds HW and
// persists. value is coerced to the slot's type. config/in slots only.
esp_err_t engine_set_slot(uint16_t id, const char *slot, double value, char *err, size_t errlen);
// Same, addressing the slot by index (RemoteOutput writes reach a peer this way).
esp_err_t engine_set_slot_idx(uint16_t id, int idx, double value, char *err, size_t errlen);
// Live-edit a Formula object's expression (no reprogram): validates+recompiles the
// RPN under the scan lock, forces a recompute next scan, and persists. id must be a
// Formula object; an invalid expression is rejected with a columned reason in err.
esp_err_t engine_set_expr(uint16_t id, const char *expr, char *err, size_t errlen);

// Scripts. Creating or changing one compiles it first; a mistake changes nothing and gives
// its line and column. On a change every object that uses the script restarts with the new
// code: settings, retained values and wires are kept by name, and *dropped counts the wires
// whose slot is gone. new_name (or NULL) renames.
esp_err_t engine_set_script(const char *name, const char *new_name, const char *src, int *dropped,
                            int *line, int *col, char *err, size_t errlen);
esp_err_t engine_del_script(const char *name, char *err, size_t errlen);   // refused while in use
void      engine_save_retained(void);        // "retain" variables; also done every few minutes

// Live incremental structural edits (wiresheet add/delete between scans, no full
// reprogram -- other objects keep their runtime state + HW). Each validates, mutates
// the running program under the scan lock, recomputes exec order where needed, and
// persists. jo/jl are single parsed object/link elements (same shape as /api/program).
struct cJSON;
esp_err_t engine_add_object(struct cJSON *jo, char *err, size_t errlen);
esp_err_t engine_del_object(uint16_t id, char *err, size_t errlen);
esp_err_t engine_add_link(struct cJSON *jl, char *err, size_t errlen);
esp_err_t engine_del_link(uint16_t dst_id, const char *dst_slot, char *err, size_t errlen);
esp_err_t engine_move_object(uint16_t id, int x, int y, char *err, size_t errlen);
esp_err_t engine_rename_object(uint16_t id, const char *name, char *err, size_t errlen);

// Read one live slot value, addressed by index (idx>=0) or name (idx<0). Fills the
// resolved slot/object names (either out buffer may be NULL). Returns false if the
// object or slot does not exist. Used by GET /api/slotval and the remote fetcher.
bool engine_read_slot(uint16_t id, int idx, const char *name,
                      float *v, bool *is_bool,
                      char *slot_out, size_t slot_len, char *obj_out, size_t obj_len);

// Serialization (caller frees the returned malloc'd string, or NULL on error)
char     *engine_program_json(void);         // objects + links + scan (config/in)
char     *engine_live_json(void);            // live slot values for monitoring
char     *engine_exec_json(void);            // execution order + feedback back-edges (GET /api/exec)

char     *engine_scripts_json(void);         // each script's slots, for the wiresheet
char     *engine_script_check_json(const char *src);   // compile only: slots and variables, or the mistake
char     *engine_script_live_json(uint16_t id);        // variables, print() output and fault of one object

uint32_t  engine_get_scan_ms(void);
esp_err_t engine_set_scan_ms(uint32_t ms);   // persists

// Console helpers
void      engine_dump(void);
int       engine_obj_count(void);

#ifdef __cplusplus
}
#endif
