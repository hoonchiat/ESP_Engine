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

#define ESP_ENGINE_VERSION "1.5.0-dev"   // firmware/app version; surfaced in /api/meta, the UI header, and backups

#define MAX_OBJS     128   // exec[] indices are uint8_t, so 256 is the hard ceiling
#define MAX_LINKS    300
#define MAX_SLOTS    34   // CurveFit needs 33 (in,out,nPts + 15 x/y pairs); keep IN slots at index <16 for in_driven
#define STATE_WORDS  4
#define OBJ_NAME_LEN 24

typedef enum { VT_BOOL, VT_FLOAT } val_type_t;
typedef enum { DIR_CONFIG, DIR_IN, DIR_OUT } slot_dir_t;
typedef enum { CAT_INPUT, CAT_CONTROL, CAT_OUTPUT } obj_cat_t;

typedef struct { val_type_t type; union { bool b; float f; } v; } slot_val_t;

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
} obj_inst_t;

typedef struct { uint16_t src_obj, dst_obj; uint8_t src_slot, dst_slot; } link_t;

typedef struct {
    obj_inst_t objs[MAX_OBJS];   uint16_t obj_count;
    link_t     links[MAX_LINKS]; uint16_t link_count;
    uint8_t    exec[MAX_OBJS];               // object indices in execution order
    uint32_t   scan_ms;
} program_t;

// Lifecycle ---------------------------------------------------------------
void      engine_init(void);                 // load from NVS + start scan task

// Program management ------------------------------------------------------
// Parse JSON, validate, persist to NVS, and hot-swap the running program.
// On failure, writes a human-readable reason into err (if err != NULL).
esp_err_t engine_apply_json(const char *json, size_t len, char *err, size_t errlen);
esp_err_t engine_clear(void);                // empty program + persist

// Live-edit one slot on the running program (no reprogram); re-binds HW and
// persists. value is coerced to the slot's type. config/in slots only.
esp_err_t engine_set_slot(uint16_t id, const char *slot, double value, char *err, size_t errlen);

// Serialization (caller frees the returned malloc'd string, or NULL on error)
char     *engine_program_json(void);         // objects + links + scan (config/in)
char     *engine_live_json(void);            // live slot values for monitoring

uint32_t  engine_get_scan_ms(void);
esp_err_t engine_set_scan_ms(uint32_t ms);   // persists

// Console helpers
void      engine_dump(void);
int       engine_obj_count(void);

#ifdef __cplusplus
}
#endif
