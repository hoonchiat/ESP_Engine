/*
 * bacnet_objects.c — in-RAM object store + bacnet_object_io_t vtable. See header.
 */
#include "bacnet_objects.h"
#include <string.h>
#include <stdio.h>
#include <math.h>

#define UNIT_DEG_C   62
#define UNIT_NO      95
#define DEF_STATES   BACNET_N_MODES

/* ESP_Engine exposes AI, AO, AV, BI, BO, BV, MSV. Counts in the header. */
typedef struct { uint16_t type; uint8_t count; } bac_typedef_t;
static const bac_typedef_t TYPEDEFS[] = {
    { BACNET_OBJ_ANALOG_INPUT,  BACNET_N_INPUTS }, { BACNET_OBJ_ANALOG_OUTPUT, BACNET_N_AO },
    { BACNET_OBJ_ANALOG_VALUE,  BACNET_N_OTHER },  { BACNET_OBJ_BINARY_INPUT,  BACNET_N_INPUTS },
    { BACNET_OBJ_BINARY_OUTPUT, BACNET_N_OTHER },  { BACNET_OBJ_BINARY_VALUE,  BACNET_N_OTHER },
    { BACNET_OBJ_MULTISTATE_VALUE, BACNET_N_OTHER },
};
#define N_TYPEDEFS ((int)(sizeof(TYPEDEFS) / sizeof(TYPEDEFS[0])))
#define N_OBJS     BACNET_N_OBJS

typedef struct {
    uint16_t type;
    uint32_t inst;
    char     name[12];           /* e.g. "AI-0" */
    uint16_t units;              /* analog */
    uint16_t num_states;         /* multistate */
    bool     out_of_service;
    bool     valid;
    float    pv;                 /* inputs/values; also the cached effective for outputs */
    /* commandable (outputs) */
    float    prio_val[16];
    bool     prio_null[16];
    float    relinquish_default;
    float    cov_increment;      /* analog only: COV significant-change threshold */
    volatile uint32_t client_writes;   /* accepted from the network; the scan task reads it */
} obj_t;

static obj_t g_objs[N_OBJS];
static bool  g_ready;
static bacnet_output_observer_t g_output_observer;   /* firmware hardware hook */
static volatile uint32_t g_cov_gen;                  /* bumps on any effective-PV / OOS change (see header) */

static bool cls_analog(uint16_t t)
{ return t == BACNET_OBJ_ANALOG_INPUT || t == BACNET_OBJ_ANALOG_OUTPUT || t == BACNET_OBJ_ANALOG_VALUE; }
static bool cls_binary(uint16_t t)
{ return t == BACNET_OBJ_BINARY_INPUT || t == BACNET_OBJ_BINARY_OUTPUT || t == BACNET_OBJ_BINARY_VALUE; }
static bool cls_multistate(uint16_t t)
{ return t == BACNET_OBJ_MULTISTATE_INPUT || t == BACNET_OBJ_MULTISTATE_OUTPUT || t == BACNET_OBJ_MULTISTATE_VALUE; }
static bool cls_output(uint16_t t)
{ return t == BACNET_OBJ_ANALOG_OUTPUT || t == BACNET_OBJ_BINARY_OUTPUT || t == BACNET_OBJ_MULTISTATE_OUTPUT; }
static bool cls_input(uint16_t t)
{ return t == BACNET_OBJ_ANALOG_INPUT || t == BACNET_OBJ_BINARY_INPUT || t == BACNET_OBJ_MULTISTATE_INPUT; }
static bool cls_value(uint16_t t)
{ return t == BACNET_OBJ_ANALOG_VALUE || t == BACNET_OBJ_BINARY_VALUE || t == BACNET_OBJ_MULTISTATE_VALUE; }
/* Commandable = carries a 16-level priority array + Relinquish_Default. ESP_Engine
 * makes the outputs AND the value objects commandable so the control
 * engine can drive them at fixed priorities while a BMS writes at others. */
static bool cls_commandable(uint16_t t)
{ return cls_output(t) || cls_value(t); }

/* Notify the firmware layer that an output's effective value was refreshed.
 * o->pv holds the resolved effective value for outputs (see effective()). */
static void notify_output(const obj_t *o)
{
    if (g_output_observer && cls_output(o->type))
        g_output_observer(o->type, o->inst, o->pv);
}

void bacnet_objects_set_output_observer(bacnet_output_observer_t cb)
{
    g_output_observer = cb;
}

static const char *type_abbr(uint16_t t)
{
    switch (t) {
    case BACNET_OBJ_ANALOG_INPUT:      return "AI";
    case BACNET_OBJ_ANALOG_OUTPUT:     return "AO";
    case BACNET_OBJ_ANALOG_VALUE:      return "AV";
    case BACNET_OBJ_BINARY_INPUT:      return "BI";
    case BACNET_OBJ_BINARY_OUTPUT:     return "BO";
    case BACNET_OBJ_BINARY_VALUE:      return "BV";
    case BACNET_OBJ_MULTISTATE_INPUT:  return "MSI";
    case BACNET_OBJ_MULTISTATE_OUTPUT: return "MSO";
    case BACNET_OBJ_MULTISTATE_VALUE:  return "MSV";
    default:                           return "OBJ";
    }
}

static obj_t *find(uint16_t type, uint32_t inst)
{
    for (int i = 0; i < N_OBJS; ++i)
        if (g_objs[i].type == type && g_objs[i].inst == inst) return &g_objs[i];
    return NULL;
}

/* effective present value of an object */
static float effective(const obj_t *o)
{
    if (cls_commandable(o->type)) {
        for (int s = 0; s < 16; ++s)
            if (!o->prio_null[s]) return o->prio_val[s];
        return o->relinquish_default;
    }
    return o->pv;
}

/* COV change tracking. Call after mutating an object with the effective value
 * and Out_Of_Service captured *before* the mutation; bumps the global
 * change-generation iff COV-relevant state actually moved. Driven from every
 * value/priority/OOS write so the bridge can detect changes at scan rate
 * instead of a 1 Hz poll, without missing changes. */
static void cov_track(const obj_t *o, float eff_before, bool oos_before)
{
    if (effective(o) != eff_before || o->out_of_service != oos_before) g_cov_gen++;
}

uint32_t bacnet_objects_cov_gen(void) { return g_cov_gen; }

/* clamp/validate a candidate value for the class; returns 0 ok, 1 out-of-range */
static int check_range(uint16_t type, uint16_t num_states, float v)
{
    if (cls_binary(type)) {
        return (v > -0.5f && v < 1.5f) ? 0 : 1;
    }
    if (cls_multistate(type)) {
        return (v >= 0.5f && v < (float)num_states + 0.5f) ? 0 : 1;
    }
    return isfinite(v) ? 0 : 1;   /* analog */
}

void bacnet_objects_init(void)
{
    memset(g_objs, 0, sizeof(g_objs));
    int k = 0;
    for (int t = 0; t < N_TYPEDEFS; ++t) {
        for (int inst = 0; inst < TYPEDEFS[t].count; ++inst) {
            obj_t *o = &g_objs[k++];
            o->type = TYPEDEFS[t].type;
            o->inst = (uint32_t)inst;
            snprintf(o->name, sizeof(o->name), "%s-%d", type_abbr(o->type), inst);
            o->units = cls_analog(o->type) ? UNIT_DEG_C : UNIT_NO;
            o->num_states = cls_multistate(o->type) ? DEF_STATES : 0;
            o->out_of_service = false;
            o->valid = true;
            /* commandable defaults: all slots NULL, sensible relinquish default */
            for (int s = 0; s < 16; ++s) { o->prio_val[s] = 0.0f; o->prio_null[s] = true; }
            o->relinquish_default = cls_multistate(o->type) ? 1.0f : 0.0f;
            o->cov_increment = cls_analog(o->type) ? 0.1f : 0.0f;   /* analog COV threshold */
            /* non-output initial present value */
            o->pv = cls_multistate(o->type) ? 1.0f : 0.0f;
        }
    }
    g_ready = true;
}

/* ---- vtable implementation ----------------------------------------------- */
static uint32_t io_count(void) { return (uint32_t)N_OBJS; }

static bool io_at(uint32_t index, uint16_t *type, uint32_t *instance)
{
    if (index >= (uint32_t)N_OBJS) return false;
    *type = g_objs[index].type; *instance = g_objs[index].inst;
    return true;
}

static bool io_info(uint16_t type, uint32_t inst, const char **name,
                    bool *writable, uint16_t *units, uint16_t *num_states)
{
    obj_t *o = find(type, inst);
    if (!o) return false;
    if (name)       *name = o->name;
    if (writable)   *writable = cls_value(type) || cls_output(type);
    if (units)      *units = cls_analog(type) ? o->units : UNIT_NO;
    if (num_states) *num_states = cls_multistate(type) ? o->num_states : 0;
    return true;
}

static float io_get(uint16_t type, uint32_t inst, bool *valid)
{
    obj_t *o = find(type, inst);
    if (!o) { if (valid) *valid = false; return 0.0f; }
    if (valid) *valid = o->valid;
    return effective(o);
}

static int io_set(uint16_t type, uint32_t inst, float value)
{
    obj_t *o = find(type, inst);
    if (!o) return 2;
    if (cls_commandable(type)) return 2;            /* commandables go via set_priority */
    if (cls_input(type) && !o->out_of_service) return 2;   /* read-only unless overridden */
    if (check_range(type, o->num_states, value)) return 1;
    float eb = effective(o); bool ob = o->out_of_service;
    o->pv = value;
    cov_track(o, eb, ob);
    return 0;
}

static bool io_get_oos(uint16_t type, uint32_t inst)
{
    obj_t *o = find(type, inst);
    return o ? o->out_of_service : false;
}

static int io_set_oos(uint16_t type, uint32_t inst, bool oos)
{
    obj_t *o = find(type, inst);
    if (!o) return 2;
    float eb = effective(o); bool ob = o->out_of_service;
    o->out_of_service = oos;
    cov_track(o, eb, ob);
    return 0;
}

static bool io_get_priority(uint16_t type, uint32_t inst, uint8_t slot, float *val)
{
    obj_t *o = find(type, inst);
    if (!o || !cls_commandable(type) || slot < 1 || slot > 16) return false;
    if (o->prio_null[slot - 1]) return false;
    *val = o->prio_val[slot - 1];
    return true;
}

static bool io_get_relinquish_default(uint16_t type, uint32_t inst, float *val)
{
    obj_t *o = find(type, inst);
    if (!o || !cls_commandable(type)) return false;
    *val = o->relinquish_default;
    return true;
}

static int set_priority(uint16_t type, uint32_t inst, float val, uint8_t prio, bool relinquish)
{
    obj_t *o = find(type, inst);
    if (!o || !cls_commandable(type)) return 2;
    if (prio < 1 || prio > 16) return 1;
    float eb = effective(o); bool ob = o->out_of_service;
    if (relinquish) {
        o->prio_null[prio - 1] = true;
    } else {
        if (check_range(type, o->num_states, val)) return 1;
        o->prio_val[prio - 1] = cls_multistate(type) ? floorf(val + 0.5f) : val;
        o->prio_null[prio - 1] = false;
    }
    o->pv = effective(o);                           /* refresh cache */
    notify_output(o);                               /* drive hardware (LED, ...) */
    cov_track(o, eb, ob);
    return 0;
}

static int io_set_priority(uint16_t type, uint32_t inst, float val, uint8_t prio, bool relinquish)
{
    int r = set_priority(type, inst, val, prio, relinquish);
    if (r == 0) find(type, inst)->client_writes++;
    return r;
}

bool bacnet_objects_client_writes(uint16_t type, uint32_t inst, uint32_t *n)
{
    obj_t *o = find(type, inst);
    if (o) *n = o->client_writes;
    return o != NULL;
}

const char *bacnet_mode_text(uint32_t state)
{
    static const char *const T[BACNET_N_MODES] = { "Occupied", "Unoccupied", "Warm-up", "Cool-down" };
    return state >= 1 && state <= BACNET_N_MODES ? T[state - 1] : "";
}

static bool io_get_cov_increment(uint16_t type, uint32_t inst, float *val)
{
    obj_t *o = find(type, inst);
    if (!o || !cls_analog(type)) return false;
    if (val) *val = o->cov_increment;
    return true;
}

static int io_set_cov_increment(uint16_t type, uint32_t inst, float val)
{
    obj_t *o = find(type, inst);
    if (!o || !cls_analog(type)) return 2;          /* not analog -> denied */
    if (!isfinite(val) || val < 0.0f) return 1;     /* COV_Increment is a non-negative REAL */
    o->cov_increment = val;
    return 0;
}

static const bacnet_object_io_t IO = {
    io_count, io_at, io_info, io_get, io_set,
    io_get_oos, io_set_oos,
    io_get_priority, io_get_relinquish_default, io_set_priority,
    io_get_cov_increment, io_set_cov_increment,
};

const bacnet_object_io_t *bacnet_objects_io(void)
{
    if (!g_ready) bacnet_objects_init();
    return &IO;
}

void bacnet_objects_sim_set(uint16_t type, uint32_t inst, float value)
{
    obj_t *o = find(type, inst);
    if (!o) return;
    float eb = effective(o); bool ob = o->out_of_service;
    if (cls_commandable(type)) { o->relinquish_default = value; o->pv = effective(o); notify_output(o); }
    else                       { o->pv = value; }
    o->valid = true;
    cov_track(o, eb, ob);
}

// Set the engineering Units (property 117) of an analog object. The operator
// configures this per point via the wiresheet; the bridge pushes it here on
// program apply. Enum is an ASHRAE 135 EngineeringUnits value. No-op for a
// non-analog or unknown object (binaries have no Units property).
void bacnet_objects_set_units(uint16_t type, uint32_t inst, uint16_t units)
{
    obj_t *o = find(type, inst);
    if (o && cls_analog(type)) o->units = units;
}

bool bacnet_objects_effective(uint16_t type, uint32_t inst, float *out)
{
    obj_t *o = find(type, inst);
    if (!o) return false;
    if (out) *out = effective(o);
    return true;
}

int bacnet_objects_command(uint16_t type, uint32_t inst, uint8_t prio, float value, bool relinquish)
{
    return set_priority(type, inst, value, prio, relinquish);
}

bool bacnet_objects_active_priority(uint16_t type, uint32_t inst, int *prio)
{
    obj_t *o = find(type, inst);
    if (!o) return false;
    int p = 0;
    if (cls_commandable(type))
        for (int s = 0; s < 16; ++s) if (!o->prio_null[s]) { p = s + 1; break; }
    if (prio) *prio = p;      /* 1..16 driving slot, or 0 = relinquished to default */
    return true;
}
