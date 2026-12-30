// engine.c - control-engine runtime: scan task, persistence, JSON, validation.
#include "engine.h"
#include "objects.h"
#include "bacnet_bridge.h"
#include "app_cores.h"   // CORE_ENGINE / CORE_NET task affinity (no-op on single-core)
#include "net_remote.h"  // cross-device data sharing (RemoteInput/RemoteOutput targets)
#include "expr.h"        // Formula object: compile/validate the user expression
#include "script.h"      // Script objects
#ifdef ESP_ENGINE_BOARD_IO
#include "board_io.h"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include "esp_log.h"
#include "esp_timer.h"
#ifndef ESP_ENGINE_HOST_PORT
#include "esp_system.h"      // esp_register_shutdown_handler
#endif
#include "esp_heap_caps.h"   // heap_caps_calloc: pin the program to internal RAM (see below)
#include "cJSON.h"

static const char *TAG = "engine";
static const char *NVS_NS  = "program";
static const char *NVS_KEY = "graph", *NVS_RETAIN = "retain";
#define RETAIN_MS 300000                    // how often changed "retain" variables go to flash

static int bacnet_group(const obj_type_t *t, const char **slot);
static script_def_t *find_script(const program_t *p, const char *name);
static program_t       *s_prog = NULL;      // active program (heap)
static SemaphoreHandle_t s_lock = NULL;
static volatile uint32_t s_scan_us = 0;     // last scan-cycle duration (microseconds)
static volatile uint32_t s_rev = 1;         // bumped by every program change; see engine_update_json

// --------------------------------------------------------------------------
// helpers
// --------------------------------------------------------------------------
static obj_inst_t *find_obj(program_t *p, uint16_t id) {
    for (uint16_t i = 0; i < p->obj_count; i++) if (p->objs[i].id == id) return &p->objs[i];
    return NULL;
}

static void init_obj_slots(obj_inst_t *o) {
    const obj_type_t *t = obj_type_of(o);
    if (!t) return;
    for (int i = 0; i < t->slot_count; i++) {
        o->slots[i].type = t->slots[i].type;
        if (t->slots[i].type == VT_BOOL) o->slots[i].v.b = (t->slots[i].def != 0.0f);
        else                             o->slots[i].v.f = t->slots[i].def;
    }
}

// Highest BACnet instance per point group (0 AV, 1 BV, 2 AI, 3 BI, 4 BO, 5 AO). The
// 16 UI / 8 AO / 8 DO board needs one AI or BI per input and one AO per output; the
// BACnet object store must grow to match before a firmware target defines the flag.
#ifdef ESP_ENGINE_BOARD_IO
static int bac_max_inst(int grp) { return (grp == 2 || grp == 3) ? 15 : 7; }
#define BAC_AO_RANGE_ERR "BACnet instance out of range"
#define BAC_RANGE_ERR    "BACnet instance out of range"
#else
static int bac_max_inst(int grp) { return (grp == 5) ? 1 : 7; }   // AO limited to the 2 DAC channels
#define BAC_AO_RANGE_ERR "AO instance must be 0-1"
#define BAC_RANGE_ERR    "BACnet instance must be 0-7"
#endif

#ifdef ESP_ENGINE_BOARD_IO
// Board-point channel rules: ch = -1 is unassigned, otherwise 1..N, and no two objects
// may share a terminal. *n = the family's channel count. Family: 0 UI, 1 AO, 2 DO, -1 none.
static int board_family(const obj_type_t *t, int *n) {
    if (!strcmp(t->name, "UniversalInput") || !strcmp(t->name, "UniversalContact")) { *n = BOARD_UI_COUNT; return 0; }
    if (!strcmp(t->name, "BoardAnalogOutput")) { *n = BOARD_AO_COUNT; return 1; }
    if (!strcmp(t->name, "BoardBinaryOutput")) { *n = BOARD_DO_COUNT; return 2; }
    return -1;
}
// Check object o against the first `count` objects of p (o itself is skipped). `ch` is
// slot 0 of every board type. NULL = ok, else a static reason.
static const char *board_ch_check(const program_t *p, uint16_t count, const obj_inst_t *o) {
    int n = 0, m = 0, fam = board_family(obj_type_of(o), &n);
    if (fam < 0) return NULL;
    int ch = whole(o->slots[0].v.f);
    if (ch == -1) return NULL;
    if (ch < 1 || ch > n) return "board channel out of range";
    for (uint16_t j = 0; j < count; j++) {
        const obj_inst_t *q = &p->objs[j];
        if (q != o && board_family(obj_type_of(q), &m) == fam && whole(q->slots[0].v.f) == ch)
            return "two objects share a board channel";
    }
    return NULL;
}
#endif

// Build the per-scan link index (program_t.exec_link / exec_link_ofs). Resolves each
// link's src/dst to object-array indices and groups link indices by the dst's exec
// position, so run_scan pulls an object's inputs by direct array access instead of
// scanning every link (and locating each source via find_obj) for every object every
// scan. O(objects * links) once per edit; the scan then runs O(objects + links).
static void build_link_index(program_t *p) {
    uint8_t  pos_of[MAX_OBJS];               // exec position of each object-array index
    uint16_t cnt[MAX_OBJS];                  // incoming-link count, then fill cursor, per exec pos
    for (uint16_t k = 0; k < p->obj_count; k++) { pos_of[p->exec[k]] = (uint8_t)k; cnt[k] = 0; }
    for (uint16_t l = 0; l < p->link_count; l++) {
        link_t *lk = &p->links[l];
        uint8_t si = 0xFF, di = 0xFF;
        for (uint16_t i = 0; i < p->obj_count; i++) {
            if (p->objs[i].id == lk->src_obj) si = (uint8_t)i;
            if (p->objs[i].id == lk->dst_obj) di = (uint8_t)i;
        }
        lk->src_idx = si; lk->dst_idx = di;
        if (si != 0xFF && di != 0xFF) cnt[pos_of[di]]++;
    }
    uint16_t acc = 0;
    for (uint16_t k = 0; k < p->obj_count; k++) {
        p->exec_link_ofs[k] = acc; acc += cnt[k]; cnt[k] = p->exec_link_ofs[k];
    }
    p->exec_link_ofs[p->obj_count] = acc;
    for (uint16_t l = 0; l < p->link_count; l++) {
        link_t *lk = &p->links[l];
        if (lk->src_idx == 0xFF || lk->dst_idx == 0xFF) continue;
        p->exec_link[cnt[pos_of[lk->dst_idx]]++] = l;
    }
}

// Deterministic ordering key for two objects that have NO dependency between them:
// (category, order, id) -- inputs before control before outputs, then the UI `order`
// field, then id. The old category/`order` intent survives purely as a tie-break;
// actual data dependencies (the topological constraint below) dominate.
static int exec_key_less(const program_t *p, int a, int b) {
    const obj_type_t *ta = obj_type_of(&p->objs[a]), *tb = obj_type_of(&p->objs[b]);
    int ca = ta ? (int)ta->category : 0x7fff, cb = tb ? (int)tb->category : 0x7fff;
    if (ca != cb)                               return ca < cb;
    if (p->objs[a].order != p->objs[b].order)   return p->objs[a].order < p->objs[b].order;
    return p->objs[a].id < p->objs[b].id;
}

// Execution order = a topological sort of the link graph: every object runs AFTER all
// objects whose outputs feed its inputs. Then run_scan's "pull current source value,
// then eval" carries a change along any acyclic path in a SINGLE scan, regardless of
// how the blocks are arranged on the wiresheet (the old category+`order` scheme let a
// reversed chain take up to N scans). Kahn's algorithm, emitting the smallest-key ready
// object each step so the result is reproducible (independent of link/object insertion
// order). A feedback cycle -- no ready object but some left -- is broken by emitting the
// smallest-key remaining object anyway; its still-pending incoming links then read last
// scan's value = a well-defined 1-scan unit delay (the only delay anywhere). run_scan()
// and build_link_index() are unchanged: the behaviour falls out of the ordering alone.
static void topo_order(program_t *p) {
    uint16_t n = p->obj_count;
    uint8_t  lsrc[MAX_LINKS], ldst[MAX_LINKS];   // each link's src/dst object-array index (0xFF=unresolved)
    uint16_t indeg[MAX_OBJS];                    // unmet prerequisites per object
    uint8_t  placed[MAX_OBJS];
    for (uint16_t i = 0; i < n; i++) { indeg[i] = 0; placed[i] = 0; }
    for (uint16_t l = 0; l < p->link_count; l++) {
        uint8_t si = 0xFF, di = 0xFF;
        for (uint16_t i = 0; i < n; i++) {
            if (p->objs[i].id == p->links[l].src_obj) si = (uint8_t)i;
            if (p->objs[i].id == p->links[l].dst_obj) di = (uint8_t)i;
        }
        lsrc[l] = si; ldst[l] = di;
        if (si != 0xFF && di != 0xFF && si != di) indeg[di]++;   // self-loop is a cycle edge, not a prerequisite
    }
    for (uint16_t placed_n = 0; placed_n < n; placed_n++) {
        int best = -1;
        // phase 0: objects with no unmet prerequisite (ready). phase 1: cycle break -- any left.
        for (int phase = 0; phase < 2 && best < 0; phase++)
            for (uint16_t i = 0; i < n; i++) {
                if (placed[i]) continue;
                if (phase == 0 && indeg[i] != 0) continue;
                if (best < 0 || exec_key_less(p, (int)i, best)) best = (int)i;
            }
        placed[best] = 1;
        p->exec[placed_n] = (uint8_t)best;
        for (uint16_t l = 0; l < p->link_count; l++)             // release this object's successors
            if (lsrc[l] == best && ldst[l] != 0xFF && ldst[l] != best &&
                !placed[ldst[l]] && indeg[ldst[l]] > 0)
                indeg[ldst[l]]--;
    }
}

static void compute_exec(program_t *p) {
    topo_order(p);
    build_link_index(p);
}

static void run_scan(program_t *p, float dt) {
    script_scan_begin();
    for (uint16_t k = 0; k < p->obj_count; k++) {
        obj_inst_t *o = &p->objs[p->exec[k]];
        o->in_driven = 0;
        // Refresh this object's linked inputs from the precomputed index: its incoming
        // links are exec_link[exec_link_ofs[k] .. exec_link_ofs[k+1]). The source is
        // reached by stored array index -- no find_obj, no full-link scan per object.
        for (uint16_t li = p->exec_link_ofs[k]; li < p->exec_link_ofs[k + 1]; li++) {
            const link_t *lk = &p->links[p->exec_link[li]];
            o->slots[lk->dst_slot].v = p->objs[lk->src_idx].slots[lk->src_slot].v;
            o->in_driven |= (uint16_t)(1u << lk->dst_slot);
        }
        const obj_type_t *t = obj_type_of(o);
        if (t && t->eval) t->eval(o, dt);
        // safety net: never let a NaN/Inf (overflow, 0/0, a bad external write)
        // propagate out of an object into links, the UI or BACnet
        if (t) for (uint8_t i = 0; i < t->slot_count; i++)
            if (t->slots[i].dir == DIR_OUT && t->slots[i].type == VT_FLOAT &&
                !isfinite(o->slots[i].v.f))
                o->slots[i].v.f = 0.0f;
    }
}

static void scan_task(void *arg) {
    (void)arg;
    ESP_LOGI(TAG, "scan task on core %d", (int)xPortGetCoreID());
    TickType_t last = xTaskGetTickCount();
    for (;;) {
        uint32_t ms = 50;
        xSemaphoreTake(s_lock, portMAX_DELAY);
        if (s_prog) {
            ms = s_prog->scan_ms ? s_prog->scan_ms : 50;
            if (s_prog->obj_count) {
                int64_t t0 = esp_timer_get_time();
                run_scan(s_prog, ms / 1000.0f);
                s_scan_us = (uint32_t)(esp_timer_get_time() - t0);
            } else {
                s_scan_us = 0;
            }
        }
        xSemaphoreGive(s_lock);
        vTaskDelayUntil(&last, pdMS_TO_TICKS(ms));
    }
}

// --------------------------------------------------------------------------
// NVS blob storage
// --------------------------------------------------------------------------
static esp_err_t save_blob(const char *key, const char *json, size_t len) {
    nvs_handle_t h;
    esp_err_t e = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (e != ESP_OK) return e;
    e = nvs_set_blob(h, key, json, len);
    if (e == ESP_OK) e = nvs_commit(h);
    nvs_close(h);
    return e;
}
static esp_err_t load_blob(const char *key, char **out, size_t *out_len) {
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return ESP_FAIL;
    size_t sz = 0;
    if (nvs_get_blob(h, key, NULL, &sz) != ESP_OK || sz == 0) { nvs_close(h); return ESP_FAIL; }
    char *buf = malloc(sz + 1);
    if (!buf) { nvs_close(h); return ESP_ERR_NO_MEM; }
    esp_err_t e = nvs_get_blob(h, key, buf, &sz);
    nvs_close(h);
    if (e != ESP_OK) { free(buf); return e; }
    buf[sz] = '\0';
    *out = buf; *out_len = sz;
    return ESP_OK;
}

static void persist_current(void) {
    char *c = engine_program_json();
    if (c) {
        if (save_blob(NVS_KEY, c, strlen(c)) != ESP_OK) ESP_LOGW(TAG, "persist failed");
        free(c);
    }
}

// Debounced persistence. Edits are frequent -- a drag fires one "move" per selected
// object, a dashboard slider writes per step -- and each persist_current() rebuilds
// the whole-program JSON (~33 KB) and commits an NVS blob (a flash erase/write). So
// instead of writing on every edit, each edit pokes this task, which writes ONCE
// after 1 s of quiet: a burst of edits collapses to a single flash write ~1 s after
// the last one. The in-memory program already changed synchronously under s_lock, so
// the UI and /ws show the new value immediately -- only the flash write is deferred.
static TaskHandle_t s_persist_task = NULL;
static void persist_task(void *arg) {
    (void)arg;
    int64_t saved = esp_timer_get_time();
    for (;;) {
        if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(RETAIN_MS)) > 0) {      // the first edit
            while (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000)) > 0) { }  // then 1 s with no further edit
            persist_current();
        }
        if (esp_timer_get_time() - saved >= (int64_t)RETAIN_MS * 1000 - 100000) { engine_save_retained(); saved = esp_timer_get_time(); }
    }
}
// Mark the program dirty: persist ~1 s after edits stop. Before the task exists (only
// during engine_init's own boot-load) fall back to a synchronous write.
static void persist_schedule(void) {
    s_rev++;
    if (s_persist_task) xTaskNotifyGive(s_persist_task);
    else                persist_current();
}

static void script_unref(script_def_t *d) {          // s_lock held
    if (!d || --d->refs > 0) return;
    script_free(d->prog); free(d->src); free(d);
}

// --------------------------------------------------------------------------
// serialization
//
// Emitted by appending straight into a grown heap buffer (no intermediate
// cJSON tree): a full 128-object / 300-link program is ~33 KB of text, but a
// cJSON DOM of it balloons to ~200 KB and nearly exhausts the C6 heap. The
// string builder peaks at roughly the output size.
// --------------------------------------------------------------------------
typedef struct { char *b; size_t len, cap; bool ok; } sbuf_t;
static void sb_init(sbuf_t *s, size_t hint) {
    s->cap = hint < 128 ? 128 : hint;
    s->b = malloc(s->cap);
    s->len = 0; s->ok = (s->b != NULL);
    if (s->ok) s->b[0] = '\0';
}
static void sb_raw(sbuf_t *s, const char *p, size_t n) {
    if (!s->ok) return;
    if (s->len + n + 1 > s->cap) {
        size_t ncap = s->cap * 2;
        while (ncap < s->len + n + 1) ncap *= 2;
        char *nb = realloc(s->b, ncap);
        if (!nb) { free(s->b); s->b = NULL; s->ok = false; return; }
        s->b = nb; s->cap = ncap;
    }
    memcpy(s->b + s->len, p, n); s->len += n; s->b[s->len] = '\0';
}
static void sb_cstr(sbuf_t *s, const char *p) { sb_raw(s, p, strlen(p)); }
static void sb_int(sbuf_t *s, long long v) { char t[24]; snprintf(t, sizeof t, "%lld", v); sb_cstr(s, t); }
static void sb_float(sbuf_t *s, float f) {
    double v = (double)f; char t[32];
    // the range comes first: converting a larger number is undefined
    if (v < 9e15 && v > -9e15 && v == (double)(long long)v) snprintf(t, sizeof t, "%lld", (long long)v);
    else snprintf(t, sizeof t, "%.9g", v);
    sb_cstr(s, t);
}
// emit "<p>" with JSON escaping (object names are user-supplied)
static void sb_qstr(sbuf_t *s, const char *p) {
    sb_raw(s, "\"", 1);
    for (; *p; p++) {
        unsigned char c = (unsigned char)*p;
        switch (c) {
            case '"':  sb_raw(s, "\\\"", 2); break;
            case '\\': sb_raw(s, "\\\\", 2); break;
            case '\n': sb_raw(s, "\\n", 2);  break;
            case '\r': sb_raw(s, "\\r", 2);  break;
            case '\t': sb_raw(s, "\\t", 2);  break;
            default:
                if (c < 0x20) { char u[8]; snprintf(u, sizeof u, "\\u%04x", c); sb_raw(s, u, 6); }
                else sb_raw(s, (const char *)&c, 1);
        }
    }
    sb_raw(s, "\"", 1);
}

static void sb_num(sbuf_t *s, double v) { char t[32]; snprintf(t, sizeof t, "%.10g", v); sb_cstr(s, t); }

char *engine_program_json(void) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
    sbuf_t s;
    sb_init(&s, 64 + (s_prog ? (size_t)s_prog->obj_count * 360 + (size_t)s_prog->link_count * 52 : 0));
    sb_cstr(&s, "{\"scan_ms\":");
    sb_int(&s, s_prog ? s_prog->scan_ms : 50);
    sb_cstr(&s, ",\"rev\":"); sb_int(&s, s_rev);          // for a guarded engine_update_json
    bool first = true;
    if (s_prog && s_prog->script_count) {
        sb_cstr(&s, ",\"scripts\":[");
        for (int i = 0; i < s_prog->script_count; i++) {
            sb_cstr(&s, i ? ",{\"name\":" : "{\"name\":"); sb_qstr(&s, s_prog->scripts[i]->name + 7);
            sb_cstr(&s, ",\"src\":"); sb_qstr(&s, s_prog->scripts[i]->src); sb_cstr(&s, "}");
        }
        sb_cstr(&s, "]");
    }
    sb_cstr(&s, ",\"objects\":[");
    if (s_prog) for (uint16_t i = 0; i < s_prog->obj_count; i++) {
        obj_inst_t *o = &s_prog->objs[i];
        const obj_type_t *t = obj_type_of(o);
        if (!t) continue;
        if (!first) sb_raw(&s, ",", 1);
        first = false;
        sb_cstr(&s, "{\"id\":");    sb_int(&s, o->id);
        sb_cstr(&s, ",\"type\":");  sb_qstr(&s, t->name);
        sb_cstr(&s, ",\"name\":");  sb_qstr(&s, o->name);
        sb_cstr(&s, ",\"order\":"); sb_int(&s, o->order);
        sb_cstr(&s, ",\"x\":");     sb_int(&s, o->x);
        sb_cstr(&s, ",\"y\":");     sb_int(&s, o->y);
        sb_cstr(&s, ",\"slots\":{");
        bool fs = true;
        for (int sidx = 0; sidx < t->slot_count; sidx++) {
            if (t->slots[sidx].dir == DIR_OUT) continue;     // persist config + in only
            if (!fs) sb_raw(&s, ",", 1);
            fs = false;
            sb_qstr(&s, t->slots[sidx].name); sb_raw(&s, ":", 1);
            if (t->slots[sidx].type == VT_BOOL) sb_cstr(&s, o->slots[sidx].v.b ? "true" : "false");
            else                                sb_float(&s, o->slots[sidx].v.f);
        }
        sb_cstr(&s, "}");                                 // close "slots"
        if (o->expr && o->expr[0]) { sb_cstr(&s, ",\"expr\":"); sb_qstr(&s, o->expr); }
        sb_cstr(&s, "}");                                 // close object
    }
    sb_cstr(&s, "],\"links\":[");
    first = true;
    if (s_prog) for (uint16_t i = 0; i < s_prog->link_count; i++) {
        link_t *lk = &s_prog->links[i];
        obj_inst_t *src = find_obj(s_prog, lk->src_obj);
        obj_inst_t *dst = find_obj(s_prog, lk->dst_obj);
        const obj_type_t *ts = src ? obj_type_of(src) : NULL;
        const obj_type_t *td = dst ? obj_type_of(dst) : NULL;
        if (!ts || !td) continue;
        if (!first) sb_raw(&s, ",", 1);
        first = false;
        sb_cstr(&s, "{\"src\":");     sb_int(&s, lk->src_obj);
        sb_cstr(&s, ",\"srcSlot\":"); sb_qstr(&s, ts->slots[lk->src_slot].name);
        sb_cstr(&s, ",\"dst\":");     sb_int(&s, lk->dst_obj);
        sb_cstr(&s, ",\"dstSlot\":"); sb_qstr(&s, td->slots[lk->dst_slot].name);
        sb_cstr(&s, "}");
    }
    sb_cstr(&s, "]}");
    xSemaphoreGive(s_lock);
    return s.ok ? s.b : NULL;   // caller frees
}

// Built every 250 ms by the /ws push task. The costly part is the per-slot float
// formatting (snprintf) plus the buffer growth -- doing it under s_lock made the
// 50 ms scan wait on the push task. So we hold the lock only long enough to
// SNAPSHOT the live values (a flat memcpy), then format the JSON outside it. Slot
// names/types/dirs come from the static type table, which never changes, so the
// formatter needs only the snapshot + obj_type(). This is what lets the scan and
// the web stack actually run in parallel once pinned to separate cores instead of
// taking turns on the lock.
char *engine_live_json(void) {
    typedef struct { uint16_t id; const obj_type_t *type; script_def_t *script; slot_val_t slots[MAX_SLOTS]; } snap_t;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    uint16_t n = s_prog ? s_prog->obj_count : 0;
    uint32_t scan_us = s_scan_us;
    snap_t *snap = n ? malloc((size_t)n * sizeof(snap_t)) : NULL;
    if (n && !snap) { xSemaphoreGive(s_lock); return NULL; }   // OOM: skip this frame
    for (uint16_t i = 0; i < n; i++) {
        snap[i].id   = s_prog->objs[i].id;
        snap[i].type = obj_type_of(&s_prog->objs[i]);
        snap[i].script = s_prog->objs[i].script;
        if (snap[i].script) snap[i].script->refs++;     // its slot names are used outside the lock
        memcpy(snap[i].slots, s_prog->objs[i].slots, sizeof(snap[i].slots));
    }
    xSemaphoreGive(s_lock);

    sbuf_t s;
    sb_init(&s, 64 + (size_t)n * 112);   // ~1 element per non-config slot (now incl. "i")
    sb_cstr(&s, "[{\"id\":-1,\"slot\":\"scan_us\",\"v\":");  // meta: actual scan-cycle time
    sb_int(&s, (long long)scan_us);
    sb_raw(&s, "}", 1);
    for (uint16_t i = 0; i < n; i++) {
        const obj_type_t *t = snap[i].type;
        if (!t) continue;
        for (int sidx = 0; sidx < t->slot_count; sidx++) {
            if (t->slots[sidx].dir == DIR_CONFIG) continue;  // config is static; skip
            sb_cstr(&s, ",{\"id\":");  sb_int(&s, snap[i].id);
            sb_cstr(&s, ",\"slot\":"); sb_qstr(&s, t->slots[sidx].name);
            sb_cstr(&s, ",\"i\":");    sb_int(&s, sidx);   // raw slot index, so a peer WS subscriber matches by (id,i)
            sb_cstr(&s, ",\"v\":");
            if (t->slots[sidx].type == VT_BOOL) sb_cstr(&s, snap[i].slots[sidx].v.b ? "true" : "false");
            else                                sb_float(&s, snap[i].slots[sidx].v.f);
            sb_raw(&s, "}", 1);
        }
    }
    sb_cstr(&s, "]");
    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (uint16_t i = 0; i < n; i++) script_unref(snap[i].script);
    xSemaphoreGive(s_lock);
    free(snap);
    return s.ok ? s.b : NULL;
}

// GET /api/exec support: the computed execution order (the order objects run each scan)
// plus "back-edges" -- links whose destination runs at/before its source, i.e. the
// feedback links that carry the 1-scan unit delay. Makes the deterministic topological
// order observable and lets the UI flag feedback loops. Caller frees. Read under s_lock
// (exec[] is only stable while the program isn't being hot-swapped).
char *engine_exec_json(void) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
    program_t *p = s_prog;
    if (!p) { xSemaphoreGive(s_lock); return strdup("{\"order\":[],\"backEdges\":[]}"); }
    uint8_t pos[MAX_OBJS];
    for (uint16_t k = 0; k < p->obj_count; k++) pos[p->exec[k]] = (uint8_t)k;
    sbuf_t s;
    sb_init(&s, 48 + (size_t)p->obj_count * 40 + (size_t)p->link_count * 28);
    sb_cstr(&s, "{\"order\":[");
    for (uint16_t k = 0; k < p->obj_count; k++) {
        obj_inst_t *o = &p->objs[p->exec[k]];
        if (k) sb_raw(&s, ",", 1);
        sb_cstr(&s, "{\"id\":");   sb_int(&s, o->id);
        sb_cstr(&s, ",\"name\":"); sb_qstr(&s, o->name);
        sb_raw(&s, "}", 1);
    }
    sb_cstr(&s, "],\"backEdges\":[");
    int first = 1;
    for (uint16_t l = 0; l < p->link_count; l++) {
        link_t *lk = &p->links[l];
        if (lk->src_idx == 0xFF || lk->dst_idx == 0xFF) continue;
        if (pos[lk->dst_idx] <= pos[lk->src_idx]) {        // dst runs at/before src -> 1-scan unit delay
            if (!first) sb_raw(&s, ",", 1);
            first = 0;
            sb_cstr(&s, "{\"src\":"); sb_int(&s, lk->src_obj);
            sb_cstr(&s, ",\"dst\":"); sb_int(&s, lk->dst_obj);
            sb_raw(&s, "}", 1);
        }
    }
    sb_cstr(&s, "]}");
    char *out = s.ok ? s.b : NULL;
    xSemaphoreGive(s_lock);
    return out;
}

// --------------------------------------------------------------------------
// apply (parse + validate + persist + hot-swap)
//
// A full program (up to MAX_OBJS objects / MAX_LINKS links) is ~30-45 KB of
// JSON, and cJSON's DOM for the whole document balloons to ~6x that (~200 KB) -
// enough to exhaust the C6 heap. So instead of parsing the whole body at once,
// we locate the "objects" and "links" arrays with a tiny string-aware scanner
// and cJSON-parse ONE element at a time, freeing each before the next. Peak
// memory is then ~body + new-program + one-element-DOM (~tens of KB), which
// scales well past 128 objects. Element reading/validation is unchanged.
// --------------------------------------------------------------------------
static const char *sk_ws(const char *p, const char *e) {
    while (p < e && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) p++;
    return p;
}
// p is at '{' or '['; return just past the matching closer (string/escape aware),
// or NULL if unbalanced before e.
static const char *sk_span(const char *p, const char *e) {
    int depth = 0; bool instr = false, esc = false;
    for (; p < e; p++) {
        char c = *p;
        if (instr) {
            if (esc) esc = false;
            else if (c == '\\') esc = true;
            else if (c == '"') instr = false;
        } else if (c == '"') instr = true;
        else if (c == '{' || c == '[') depth++;
        else if (c == '}' || c == ']') { if (--depth == 0) return p + 1; }
    }
    return NULL;
}
// Find a top-level member value for `key` in the object [buf,e) (buf at '{').
// Returns a pointer to the first char of the value, or NULL if not present.
static const char *top_value(const char *buf, const char *e, const char *key) {
    const char *p = sk_ws(buf, e);
    if (p >= e || *p != '{') return NULL;
    p++;
    size_t klen = strlen(key);
    while (1) {
        p = sk_ws(p, e);
        if (p >= e || *p == '}') return NULL;
        if (*p != '"') return NULL;
        const char *ks = p + 1, *ke = ks; bool esc = false;
        while (ke < e && (esc || *ke != '"')) { esc = (!esc && *ke == '\\'); ke++; }
        if (ke >= e) return NULL;
        const char *after = sk_ws(ke + 1, e);
        if (after >= e || *after != ':') return NULL;
        const char *val = sk_ws(after + 1, e);
        if (val >= e) return NULL;
        if ((size_t)(ke - ks) == klen && memcmp(ks, key, klen) == 0) return val;
        const char *vend;
        if (*val == '{' || *val == '[') vend = sk_span(val, e);
        else if (*val == '"') {
            const char *q = val + 1; bool es = false;
            while (q < e && (es || *q != '"')) { es = (!es && *q == '\\'); q++; }
            vend = (q < e) ? q + 1 : NULL;
        } else {
            const char *q = val;
            while (q < e && *q != ',' && *q != '}') q++;
            vend = q;
        }
        if (!vend) return NULL;
        p = sk_ws(vend, e);
        if (p < e && *p == ',') p++;
    }
}
// --------------------------------------------------------------------------
// scripts (main/script.c)
// --------------------------------------------------------------------------
static cJSON *s_boot_retained;                     // the saved "retain" values, while starting

static script_def_t *find_script(const program_t *p, const char *name) {
    for (int i = 0; i < p->script_count; i++) if (!strcmp(p->scripts[i]->name + 7, name)) return p->scripts[i];
    return NULL;
}
static const char *script_name_error(const char *n) {
    if (!n || !((n[0] >= 'A' && n[0] <= 'Z') || (n[0] >= 'a' && n[0] <= 'z'))) return "a script's name must start with a letter";
    if (strlen(n) >= SCRIPT_NAME_LEN) return "a script's name can have 23 characters at most";
    for (; *n; n++) if (!((*n >= 'A' && *n <= 'Z') || (*n >= 'a' && *n <= 'z') || (*n >= '0' && *n <= '9') || *n == '_')) return "a script's name can have letters, digits and _ only";
    return NULL;
}
static size_t script_text(const program_t *p, const script_def_t *skip) {
    size_t n = 0;
    for (int i = 0; i < p->script_count; i++) if (p->scripts[i] != skip) n += strlen(p->scripts[i]->src);
    return n;
}
static int script_retained(const script_prog_t *p) {
    int n = 0;
    for (int i = 0; i < script_var_count(p); i++) { script_var_t v = script_var(p, i); if (v.retain) n += v.len ? v.len : 1; }
    return n;
}
// Retained values of the program; objects of script `was` count as if they used `now`.
static int retained_count(const program_t *p, const script_def_t *was, const script_prog_t *now) {
    int n = 0;
    for (uint16_t i = 0; i < p->obj_count; i++) if (p->objs[i].script) n += script_retained(p->objs[i].script == was ? now : p->objs[i].script->prog);
    return n;
}
static script_def_t *script_def_new(const char *name, const char *src, script_err_t *e) {
    script_prog_t *prog = script_compile(src, e);
    script_def_t *d = prog ? calloc(1, sizeof *d) : NULL;
    char *copy = d ? strdup(src) : NULL;
    if (!copy) { if (prog) snprintf(e->msg, sizeof e->msg, "out of memory"); script_free(prog); free(d); return NULL; }
    snprintf(d->name, sizeof d->name, "Script:%s", name);
    d->src = copy; d->prog = prog; d->refs = 1;
    script_def_init(d);
    return d;
}
// Reads "scripts" into np. A script the running program already has is shared, which is how
// an object that did not change keeps its variables. Without "scripts" the running ones stay.
static const char *parse_scripts(program_t *np, const char *json, const char *end, char *msg, size_t len) {
    const char *p = top_value(json, end, "scripts");
    if (!p) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        for (int i = 0; s_prog && i < s_prog->script_count; i++) { np->scripts[i] = s_prog->scripts[i]; np->scripts[i]->refs++; np->script_count++; }
        xSemaphoreGive(s_lock);
        return NULL;
    }
    if (*p != '[') return "invalid JSON";
    for (p = sk_ws(p + 1, end); p < end && *p != ']'; ) {
        const char *ee = *p == '{' ? sk_span(p, end) : NULL;
        cJSON *j = ee ? cJSON_ParseWithLength(p, (size_t)(ee - p)) : NULL;
        if (!j) return "invalid JSON";
        const char *name = cJSON_GetStringValue(cJSON_GetObjectItem(j, "name")), *src = cJSON_GetStringValue(cJSON_GetObjectItem(j, "src"));
        const char *bad = script_name_error(name);
        if (!bad && !src) bad = "a script has no text";
        if (!bad && find_script(np, name)) bad = "two scripts have the same name";
        if (!bad && np->script_count >= MAX_SCRIPTS) bad = "too many scripts";
        if (!bad && script_text(np, NULL) + strlen(src) > MAX_SCRIPT_TEXT) bad = "the scripts are too long together";
        if (!bad) {
            xSemaphoreTake(s_lock, portMAX_DELAY);
            script_def_t *d = s_prog ? find_script(s_prog, name) : NULL;
            if (d && !strcmp(d->src, src)) d->refs++; else d = NULL;
            xSemaphoreGive(s_lock);
            script_err_t e;
            if (!d && !(d = script_def_new(name, src, &e))) { snprintf(msg, len, "script %s, line %d: %s", name, e.line, e.msg); bad = msg; }
            if (d) np->scripts[np->script_count++] = d;
        }
        cJSON_Delete(j);
        if (bad) return bad;
        p = sk_ws(ee, end);
        if (p < end && *p == ',') p = sk_ws(p + 1, end);
    }
    return p < end ? NULL : "invalid JSON";
}

static int find_var(const script_prog_t *p, const char *name, script_var_t *v) {
    for (int i = 0; i < script_var_count(p); i++) { *v = script_var(p, i); if (!strcmp(v->name, name)) return i; }
    return -1;
}
// n takes over from o, which has the same script in an older version: retained values and,
// until it has run, the outputs, both by name. Everything else starts in start().
static void script_replace(obj_inst_t *n, const obj_inst_t *o) {
    if (!n->hw) n->hw = script_new(n->script->prog);
    const obj_type_t *tn = &n->script->type, *to = &o->script->type;
    for (int i = 0; i < tn->slot_count; i++) {
        int k = tn->slots[i].dir == DIR_OUT ? slot_index(to, tn->slots[i].name) : -1;
        if (k >= 0 && to->slots[k].dir == DIR_OUT && to->slots[k].type == tn->slots[i].type) n->slots[i].v = o->slots[k].v;
    }
    if (!n->hw || !o->hw) return;
    for (int i = 0; i < script_var_count(n->script->prog); i++) {
        script_var_t a = script_var(n->script->prog, i), b;
        int k = a.retain ? find_var(o->script->prog, a.name, &b) : -1;
        if (k < 0 || !b.retain || a.type != b.type || !a.len != !b.len) continue;
        for (int j = 0; j < (a.len ? a.len < b.len ? a.len : b.len : 1); j++) script_set(n->hw, i, j, script_get(o->hw, k, j));
    }
}
// Saved as [{"id":5,"script":"Name","v":{"hours":[1.5]}}]
static void restore_retained(program_t *p, const cJSON *saved) {
    const cJSON *e, *v, *x;
    cJSON_ArrayForEach(e, saved) {
        const cJSON *id = cJSON_GetObjectItem(e, "id"); const char *name = cJSON_GetStringValue(cJSON_GetObjectItem(e, "script"));
        obj_inst_t *o = cJSON_IsNumber(id) ? find_obj(p, (uint16_t)id->valueint) : NULL;
        if (!o || !o->script || !o->hw || !name || strcmp(name, o->script->name + 7)) continue;
        cJSON_ArrayForEach(v, cJSON_GetObjectItem(e, "v")) {
            script_var_t d; int i = find_var(o->script->prog, v->string, &d), j = 0;
            if (i >= 0 && d.retain) cJSON_ArrayForEach(x, v) if (cJSON_IsNumber(x)) script_set(o->hw, i, j++, x->valuedouble);
        }
    }
}
void engine_save_retained(void) {
    static uint32_t saved;                         // what is in flash, so that it is written only when changed
    sbuf_t s; sb_init(&s, 256); sb_cstr(&s, "[");
    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (uint16_t i = 0; s_prog && i < s_prog->obj_count; i++) {
        const obj_inst_t *o = &s_prog->objs[i];
        if (!o->script || !o->hw || !script_retained(o->script->prog)) continue;
        sb_cstr(&s, s.len > 1 ? ",{\"id\":" : "{\"id\":"); sb_int(&s, o->id); sb_cstr(&s, ",\"script\":"); sb_qstr(&s, o->script->name + 7); sb_cstr(&s, ",\"v\":{");
        bool first = true;
        for (int k = 0; k < script_var_count(o->script->prog); k++) {
            script_var_t v = script_var(o->script->prog, k);
            if (!v.retain) continue;
            if (!first) sb_cstr(&s, ",");
            first = false; sb_qstr(&s, v.name); sb_cstr(&s, ":[");
            for (int j = 0; j < (v.len ? v.len : 1); j++) { if (j) sb_cstr(&s, ","); sb_num(&s, script_get(o->hw, k, j)); }
            sb_cstr(&s, "]");
        }
        sb_cstr(&s, "}}");
    }
    xSemaphoreGive(s_lock);
    sb_cstr(&s, "]");
    if (!s.ok) return;
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < s.len; i++) h = (h ^ (uint8_t)s.b[i]) * 16777619u;
    if (h != saved && (s.len > 2 || saved)) { if (save_blob(NVS_RETAIN, s.b, s.len) == ESP_OK) saved = h; else ESP_LOGW(TAG, "saving the retained values failed"); }
    free(s.b);
}

esp_err_t engine_set_script(const char *name, const char *new_name, const char *src, int *dropped, int *line, int *col, char *err, size_t errlen) {
    script_err_t e = {0};
    *dropped = *line = *col = 0;
    if (!new_name) new_name = name;
    const char *bad = script_name_error(name);
    if (!bad) bad = script_name_error(new_name);
    if (!bad && !src) bad = "a script has no text";
    script_def_t *d = bad ? NULL : script_def_new(new_name, src, &e);       // compiled outside the lock
    if (!d) { snprintf(err, errlen, "%s", bad ? bad : e.msg); *line = e.line; *col = e.col; return ESP_FAIL; }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    program_t *p = s_prog;
    script_def_t *old = p ? find_script(p, name) : NULL;
    if (!p) bad = "no program";
    else if (strcmp(name, new_name) && find_script(p, new_name)) bad = "another script has this name";
    else if (!old && p->script_count >= MAX_SCRIPTS) bad = "too many scripts";
    else if (script_text(p, old) + strlen(src) > MAX_SCRIPT_TEXT) bad = "the scripts are too long together";
    else if (old && retained_count(p, old, d->prog) > MAX_RETAINED) bad = "the scripts retain too many values (500 at most)";
    if (bad) { script_unref(d); xSemaphoreGive(s_lock); snprintf(err, errlen, "%s", bad); return ESP_FAIL; }
    if (!old) p->scripts[p->script_count++] = d;
    else if (strcmp(name, new_name) && !strcmp(old->src, src)) {   // only the name: nothing restarts
        memcpy(old->name, d->name, sizeof old->name);
        script_unref(d);
    } else {
        const obj_type_t *ta = &old->type, *tb = &d->type;
        uint16_t w = 0;
        for (uint16_t i = 0; i < p->link_count; i++) {              // wires follow their slot by name
            link_t l = p->links[i];
            const obj_inst_t *so = find_obj(p, l.src_obj), *to = find_obj(p, l.dst_obj);
            int a = l.src_slot, b = l.dst_slot;
            if (so && so->script == old) { a = slot_index(tb, ta->slots[l.src_slot].name); if (a >= 0 && (tb->slots[a].dir != DIR_OUT || tb->slots[a].type != ta->slots[l.src_slot].type)) a = -1; }
            if (to && to->script == old) { b = slot_index(tb, ta->slots[l.dst_slot].name); if (b >= 0 && (tb->slots[b].dir != DIR_IN || tb->slots[b].type != ta->slots[l.dst_slot].type)) b = -1; }
            if (a < 0 || b < 0) { ++*dropped; continue; }
            l.src_slot = (uint8_t)a; l.dst_slot = (uint8_t)b;
            p->links[w++] = l;
        }
        p->link_count = w;
        for (uint16_t i = 0; i < p->obj_count; i++) {
            if (p->objs[i].script != old) continue;
            obj_inst_t was = p->objs[i], *o = &p->objs[i];
            o->script = d; o->hw = NULL;
            init_obj_slots(o);
            for (int k = 0; k < tb->slot_count; k++) {              // settings and typed-in inputs too
                int j = tb->slots[k].dir == DIR_OUT ? -1 : slot_index(ta, tb->slots[k].name);
                if (j >= 0 && ta->slots[j].dir != DIR_OUT && ta->slots[j].type == tb->slots[k].type) o->slots[k].v = was.slots[j].v;
            }
            script_replace(o, &was);
            script_delete(was.hw);
        }
        for (int i = 0; i < p->script_count; i++) if (p->scripts[i] == old) p->scripts[i] = d;
        script_unref(old);
        compute_exec(p);
    }
    xSemaphoreGive(s_lock);
    persist_schedule();
    return ESP_OK;
}
esp_err_t engine_del_script(const char *name, char *err, size_t errlen) {
    int used = 0, at = -1;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    program_t *p = s_prog;
    for (int i = 0; p && name && i < p->script_count; i++) if (!strcmp(p->scripts[i]->name + 7, name)) at = i;
    if (at >= 0) for (uint16_t i = 0; i < p->obj_count; i++) used += p->objs[i].script == p->scripts[at];
    if (at < 0) snprintf(err, errlen, "there is no such script");
    else if (used) snprintf(err, errlen, "%d object%s this script", used, used == 1 ? " uses" : "s use");
    else {
        script_unref(p->scripts[at]);
        for (int i = at; i + 1 < p->script_count; i++) p->scripts[i] = p->scripts[i + 1];
        p->script_count--;
    }
    xSemaphoreGive(s_lock);
    if (at < 0 || used) return ESP_FAIL;
    persist_schedule();
    return ESP_OK;
}

static void sb_script_slots(sbuf_t *s, const script_prog_t *p) {
    static const char *const DIR[] = { "config", "in", "out" };
    int n; const slot_def_t *d = script_slots(p, &n);
    for (int i = 0; i < n; i++) {
        sb_cstr(s, i ? ",{\"name\":" : "{\"name\":"); sb_qstr(s, d[i].name);
        sb_cstr(s, ",\"dir\":"); sb_qstr(s, DIR[d[i].dir]);
        sb_cstr(s, d[i].type == VT_BOOL ? ",\"type\":\"bool\",\"def\":" : ",\"type\":\"float\",\"def\":"); sb_float(s, d[i].def);
        if (script_slot_is_int(p, i)) sb_cstr(s, ",\"int\":true");
        if (script_slot_doc(p, i)[0]) { sb_cstr(s, ",\"doc\":"); sb_qstr(s, script_slot_doc(p, i)); }
        sb_cstr(s, "}");
    }
}
static void sb_script_vars(sbuf_t *s, const script_prog_t *p, const script_inst_t *in) {
    static const char T[] = "bift", *const N[] = { "bool", "int", "float", "timer" };
    for (int i = 0; i < script_var_count(p); i++) {
        script_var_t v = script_var(p, i);
        sb_cstr(s, i ? ",{\"name\":" : "{\"name\":"); sb_qstr(s, v.name);
        sb_cstr(s, ",\"type\":"); sb_qstr(s, N[strchr(T, v.type) - T]);
        if (v.len) { sb_cstr(s, ",\"len\":"); sb_int(s, v.len); }
        if (v.retain) sb_cstr(s, ",\"retain\":true");
        if (in) {
            int n = v.len > 20 ? 20 : v.len;       // enough to look at
            sb_cstr(s, v.len ? ",\"v\":[" : ",\"v\":");
            for (int k = 0; k < (v.len ? n : 1); k++) {
                double x = script_get(in, i, k);
                if (k) sb_cstr(s, ",");
                if (v.type == 'b') sb_cstr(s, x != 0 ? "true" : "false"); else sb_num(s, x);
            }
            if (v.len) sb_cstr(s, "]");
        }
        sb_cstr(s, "}");
    }
}
char *engine_scripts_json(void) {
    sbuf_t s; sb_init(&s, 1024); sb_cstr(&s, "[");
    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (int i = 0; s_prog && i < s_prog->script_count; i++) {
        const script_def_t *d = s_prog->scripts[i];
        sb_cstr(&s, i ? ",{\"name\":" : "{\"name\":"); sb_qstr(&s, d->name + 7);
        sb_cstr(&s, ",\"slots\":["); sb_script_slots(&s, d->prog); sb_cstr(&s, "]}");
    }
    xSemaphoreGive(s_lock);
    sb_cstr(&s, "]");
    return s.ok ? s.b : NULL;
}
char *engine_script_check_json(const char *src) {
    script_err_t e; script_prog_t *p = script_compile(src, &e);
    sbuf_t s; sb_init(&s, 512);
    if (p) { sb_cstr(&s, "{\"ok\":true,\"slots\":["); sb_script_slots(&s, p); sb_cstr(&s, "],\"vars\":["); sb_script_vars(&s, p, NULL); sb_cstr(&s, "]}"); }
    else { sb_cstr(&s, "{\"ok\":false,\"line\":"); sb_int(&s, e.line); sb_cstr(&s, ",\"col\":"); sb_int(&s, e.col); sb_cstr(&s, ",\"error\":"); sb_qstr(&s, e.msg); sb_cstr(&s, "}"); }
    script_free(p);
    return s.ok ? s.b : NULL;
}
char *engine_script_live_json(uint16_t id) {
    sbuf_t s; sb_init(&s, 1024);
    char log[SCRIPT_LOG + 1];
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const obj_inst_t *o = s_prog ? find_obj(s_prog, id) : NULL;
    if (!o || !o->script || !o->hw) sb_cstr(&s, "{\"ok\":false,\"error\":\"not a running script\"}");
    else {
        int line; const char *f = script_fault(o->hw, &line);
        script_log(o->hw, log, sizeof log);
        sb_cstr(&s, "{\"ok\":true,\"vars\":["); sb_script_vars(&s, o->script->prog, o->hw);
        sb_cstr(&s, "],\"log\":"); sb_qstr(&s, log);
        sb_cstr(&s, ",\"steps\":"); sb_int(&s, script_ops(o->hw)); sb_cstr(&s, ",\"maxSteps\":"); sb_int(&s, SCRIPT_LOOP_OPS);
        if (f[0]) { sb_cstr(&s, ",\"fault\":"); sb_qstr(&s, f); sb_cstr(&s, ",\"line\":"); sb_int(&s, line); }
        sb_cstr(&s, "}");
    }
    xSemaphoreGive(s_lock);
    return s.ok ? s.b : NULL;
}

// Read one object element (jo) into np->objs[np->obj_count] WITHOUT incrementing
// the count; returns NULL on success or a static error message.
static const char *parse_object(program_t *np, cJSON *jo) {
    obj_inst_t *o = &np->objs[np->obj_count];
    const char *tn = cJSON_GetStringValue(cJSON_GetObjectItem(jo, "type"));
    int ti = tn ? obj_type_index(tn) : -1;
    o->script = tn && !strncmp(tn, "Script:", 7) ? find_script(np, tn + 7) : NULL;
    if (o->script) ti = OBJ_TYPE_SCRIPT;
    if (ti < 0) return tn && !strncmp(tn, "Script:", 7) ? "the program has no script for an object" : "unknown object type";
    o->type = (uint8_t)ti;
    const obj_type_t *t = obj_type_of(o);

    cJSON *jid = cJSON_GetObjectItem(jo, "id");
    o->id = cJSON_IsNumber(jid) ? (uint16_t)jid->valueint : (uint16_t)(np->obj_count + 1);
    const char *nm = cJSON_GetStringValue(cJSON_GetObjectItem(jo, "name"));
    if (nm && nm[0]) strlcpy(o->name, nm, sizeof(o->name));
    else snprintf(o->name, sizeof(o->name), "%.17s_%u", o->script ? t->name + 7 : t->name, (unsigned)o->id);

    cJSON *jord = cJSON_GetObjectItem(jo, "order"); o->order = cJSON_IsNumber(jord) ? (uint8_t)jord->valueint : 0;
    cJSON *jx = cJSON_GetObjectItem(jo, "x"); o->x = cJSON_IsNumber(jx) ? (int16_t)jx->valueint : 0;
    cJSON *jy = cJSON_GetObjectItem(jo, "y"); o->y = cJSON_IsNumber(jy) ? (int16_t)jy->valueint : 0;
    o->hw = NULL; o->hw2 = NULL; o->hw_aux = -1;
    // NB: plain assignment, never free() -- a slot vacated by del_object's tail shift
    // can still hold a duplicate expr pointer that a live object owns.
    o->expr = NULL;
    memset(o->state, 0, sizeof(o->state));
    init_obj_slots(o);

    cJSON *sl = cJSON_GetObjectItem(jo, "slots"), *sv = NULL;
    if (sl && cJSON_IsObject(sl)) cJSON_ArrayForEach(sv, sl) {
        int si = slot_index(t, sv->string);
        if (si < 0 || t->slots[si].dir == DIR_OUT) continue;
        if (t->slots[si].type == VT_BOOL) o->slots[si].v.b = cJSON_IsTrue(sv) || (cJSON_IsNumber(sv) && sv->valuedouble != 0);
        else                              o->slots[si].v.f = (float)sv->valuedouble;
    }
    // Formula source string (heap). Done LAST so any earlier error-return above never
    // leaves a dangling strdup; the apply/add_object error paths free it otherwise.
    const char *ex = cJSON_GetStringValue(cJSON_GetObjectItem(jo, "expr"));
    if (ex && ex[0]) {
        size_t n = strlen(ex);
        if (n > EXPR_MAX_SRC) n = EXPR_MAX_SRC;   // bound; validation also rejects over-long
        o->expr = malloc(n + 1);
        if (o->expr) { memcpy(o->expr, ex, n); o->expr[n] = 0; }
    }
    return NULL;
}
// Read one link element (jl) into np->links[np->link_count] WITHOUT incrementing;
// returns NULL on success or a static error message.
static const char *parse_link(program_t *np, cJSON *jl) {
    cJSON *js = cJSON_GetObjectItem(jl, "src"), *jd = cJSON_GetObjectItem(jl, "dst");
    const char *ss = cJSON_GetStringValue(cJSON_GetObjectItem(jl, "srcSlot"));
    const char *ds = cJSON_GetStringValue(cJSON_GetObjectItem(jl, "dstSlot"));
    if (!cJSON_IsNumber(js) || !cJSON_IsNumber(jd) || !ss || !ds) return "malformed link";
    obj_inst_t *src = find_obj(np, (uint16_t)js->valueint);
    obj_inst_t *dst = find_obj(np, (uint16_t)jd->valueint);
    if (!src || !dst) return "link references missing object";
    const obj_type_t *ts = obj_type_of(src), *td = obj_type_of(dst);
    int si = slot_index(ts, ss), di = slot_index(td, ds);
    if (si < 0 || di < 0) return "link references missing slot";
    if (ts->slots[si].dir != DIR_OUT) return "link source must be an OUT slot";
    if (td->slots[di].dir != DIR_IN)  return "link dest must be an IN slot";
    if (ts->slots[si].type != td->slots[di].type) return "link type mismatch";
    for (uint16_t k = 0; k < np->link_count; k++)
        if (np->links[k].dst_obj == dst->id && np->links[k].dst_slot == di) return "input slot already linked";
    link_t *lk = &np->links[np->link_count];
    lk->src_obj = src->id; lk->src_slot = (uint8_t)si;
    lk->dst_obj = dst->id; lk->dst_slot = (uint8_t)di;
    return NULL;
}

// Free a retired/rejected program: each object's Formula source string (o->expr)
// plus the struct. o->hw (compiled RPN / HW handles) is released by objects_unbind
// before a LIVE program is retired; a never-bound program (apply error path) has
// o->hw == NULL, so freeing expr + the struct here is sufficient and safe.
static void free_program(program_t *p) {
    if (!p) return;
    for (uint16_t i = 0; i < p->obj_count; i++) free(p->objs[i].expr);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (int i = 0; i < p->script_count; i++) script_unref(p->scripts[i]);
    xSemaphoreGive(s_lock);
    free(p);
}

// --------------------------------------------------------------------------
// In-place update: carry the running state of `old` into `np`
// --------------------------------------------------------------------------
// The config a bind() depends on: every CONFIG slot plus the Formula source.
static bool same_binding(const obj_inst_t *a, const obj_inst_t *b, const obj_type_t *t) {
    if (a->script) return a->script == b->script;      // a script reads its settings every scan
    for (int i = 0; i < t->slot_count; i++) {
        if (t->slots[i].dir != DIR_CONFIG) continue;
        if (t->slots[i].type == VT_BOOL ? a->slots[i].v.b != b->slots[i].v.b
                                        : a->slots[i].v.f != b->slots[i].v.f) return false;
    }
    return strcmp(a->expr ? a->expr : "", b->expr ? b->expr : "") == 0;
}
// Release the priorities this engine wrote (1/5/16) for a commandable point that no
// object in `np` drives any more. A BMS write at another priority is left alone.
static void release_bacnet(const obj_inst_t *o, const obj_type_t *t, const program_t *np) {
    const char *sl = NULL;
    int g = bacnet_group(t, &sl);
    bac_pt_t pt;
    if      (g == 0) pt = BAC_PT_AV;
    else if (g == 1) pt = BAC_PT_BV;
    else if (g == 4) pt = BAC_PT_BO;
    else if (g == 5) pt = BAC_PT_AO;
    else return;
    int inst = whole(o->slots[slot_index(t, sl)].v.f);
    if (inst < 0) return;
    for (uint16_t i = 0; i < np->obj_count; i++) {
        const obj_type_t *n = obj_type_of(&np->objs[i]);
        const char *ns = NULL;
        if (bacnet_group(n, &ns) == g && whole(np->objs[i].slots[slot_index(n, ns)].v.f) == inst) return;
    }
    static const int PR[] = { 1, 5, 16 };
    for (int k = 0; k < 3; k++) bacnet_cmd(pt, inst, PR[k], 0, true);
}
// Swap `np` in for `old` without disturbing what they have in common. Runs with s_lock
// held, so it falls between two scans. An object is "the same" when id and type match:
// it keeps its timers, integrals, latches, output values and, if its config is
// unchanged, its hardware handle. Only objects that are new, gone or reconfigured
// touch the hardware.
static void swap_keep(program_t *old, program_t *np) {
    uint8_t kept[MAX_OBJS] = {0};              // 1 = old object carries on in np
    uint8_t bind[MAX_OBJS] = {0};              // 1 = np object still needs bind()
    for (uint16_t i = 0; i < np->obj_count; i++) {
        obj_inst_t *n = &np->objs[i], *o = find_obj(old, n->id);
        const obj_type_t *t = obj_type_of(n);
        bind[i] = 1;
        if (!o || o->type != n->type || (n->script && strcmp(n->script->name, o->script->name))) continue;
        kept[o - old->objs] = 1;
        if (n->script != o->script) {          // the script was changed: it starts again
            script_replace(n, o);
            t->unbind(o);                      // frees the variables of the old version
            bind[i] = !n->hw;
            continue;
        }
        memcpy(n->state, o->state, sizeof n->state);
        for (int k = 0; k < t->slot_count; k++)
            if (t->slots[k].dir == DIR_OUT) n->slots[k].v = o->slots[k].v;
        if (same_binding(o, n, t)) {
            n->hw = o->hw; n->hw2 = o->hw2; n->hw_aux = o->hw_aux;
            o->hw = o->hw2 = NULL;             // now owned by np
            bind[i] = 0;
        } else if (t->unbind) t->unbind(o);
    }
    // Wired inputs show their source's value at once instead of a default until the next scan.
    for (uint16_t i = 0; i < np->link_count; i++) {
        const link_t *l = &np->links[i];
        if (l->src_idx != 0xFF && l->dst_idx != 0xFF)
            np->objs[l->dst_idx].slots[l->dst_slot].v = np->objs[l->src_idx].slots[l->src_slot].v;
    }
    for (uint16_t i = 0; i < old->obj_count; i++) {
        obj_inst_t *o = &old->objs[i];
        const obj_type_t *t = obj_type_of(o);
        if (!kept[i] && t->unbind) t->unbind(o);
        release_bacnet(o, t, np);
        objects_release_output(o, np);         // an output nobody drives any more goes off
    }
    for (uint16_t i = 0; i < np->obj_count; i++) {
        const obj_type_t *t = obj_type_of(&np->objs[i]);
        if (bind[i] && t->bind && t->bind(&np->objs[i]) != ESP_OK)
            ESP_LOGW(TAG, "bind failed for '%s' (%s)", np->objs[i].name, t->name);
    }
}

// keep = false: replace the program outright (every object starts afresh).
// keep = true: engine_update_json. rev >= 0 must still be the running program's revision.
static esp_err_t apply_json(const char *json, size_t len, bool keep, long long rev, char *err, size_t errlen) {
    const char *emsg = "error";
    // Optional detail appended to the error so a rejection names the offending
    // object (and slot/value) instead of just the reason. Each failing check
    // sets these inline right before `goto fail`; left unset = no detail.
    const char *edet_name = NULL;  // object name, or NULL for no detail
    int         edet_id   = 0;     // object id
    const char *edet_slot = NULL;  // slot name, or NULL to omit the slot
    long long   edet_val  = 0;     // offending numeric value for that slot
    int         edet_hasval = 0;   // 1 if edet_val is meaningful
    char        fbuf[176];         // holds a formatted formula-error reason for emsg
    const char *end = json + len;
    const char *root = sk_ws(json, end);
    if (root >= end || *root != '{') { if (err) snprintf(err, errlen, "invalid JSON"); return ESP_FAIL; }

    // Pin the program to INTERNAL SRAM. With PSRAM enabled (S3 N16R8) the default
    // allocator would place this >32 KB struct in slow PSRAM, and the scan reads/
    // writes it every cycle -- keep the real-time path on fast on-chip RAM. On
    // targets without PSRAM, MALLOC_CAP_INTERNAL is simply the normal heap.
    program_t *np = heap_caps_calloc(1, sizeof(program_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!np) np = calloc(1, sizeof(program_t));   // internal full (e.g. a near-max program being double-buffered during apply): fall back to any RAM (incl. PSRAM) so the edit still succeeds
    if (!np) { if (err) snprintf(err, errlen, "out of memory"); return ESP_ERR_NO_MEM; }
    np->scan_ms = 50;

    const char *smv = top_value(json, end, "scan_ms");
    if (smv) { int v = whole((float)strtod(smv, NULL)); if (v < 10) v = 10; if (v > 60000) v = 60000; np->scan_ms = v; }

    emsg = parse_scripts(np, json, end, fbuf, sizeof fbuf);
    if (emsg) goto fail;

    // objects: parse each array element on its own to bound peak memory
    const char *objs = top_value(json, end, "objects");
    // Harden: a body with no (or malformed) "objects" array is corrupt/truncated JSON.
    // Without this the lenient scanner would treat it as an empty program and silently
    // WIPE the running program while returning 200 -- a partial/garbled POST = data loss.
    // A real program (and the UI's Clear = empty "objects":[]) always carries the key.
    if (!objs || *objs != '[') { emsg = "invalid JSON: missing or malformed \"objects\" array"; goto fail; }
    {
        const char *p = objs + 1;
        while (1) {
            p = sk_ws(p, end);
            if (p >= end) { emsg = "invalid JSON"; goto fail; }
            if (*p == ']') break;
            if (*p != '{') { emsg = "invalid JSON"; goto fail; }
            const char *ee = sk_span(p, end);
            if (!ee) { emsg = "invalid JSON"; goto fail; }
            if (np->obj_count >= MAX_OBJS) { emsg = "too many objects"; goto fail; }
            cJSON *jo = cJSON_ParseWithLength(p, (size_t)(ee - p));
            if (!jo) { emsg = "invalid JSON"; goto fail; }
            const char *e2 = parse_object(np, jo);
            cJSON_Delete(jo);
            if (e2) { emsg = e2; goto fail; }
            np->obj_count++;
            p = sk_ws(ee, end);
            if (p < end && *p == ',') p++;
        }
    }

    // validate names, ids, pins
    for (uint16_t i = 0; i < np->obj_count; i++) {
        obj_inst_t *o = &np->objs[i];
        const obj_type_t *t = obj_type_of(o);
        for (uint16_t j = 0; j < i; j++) {
            if (strcmp(np->objs[j].name, o->name) == 0) { emsg = "duplicate object name"; edet_name = o->name; edet_id = o->id; goto fail; }
            if (np->objs[j].id == o->id)                { emsg = "duplicate object id";   edet_name = o->name; edet_id = o->id; goto fail; }
        }
#ifdef ESP_ENGINE_BOARD_IO
        { const char *be = board_ch_check(np, i, o);
          if (be) { emsg = be; edet_name = o->name; edet_id = o->id; edet_slot = "ch"; edet_val = whole(o->slots[0].v.f); edet_hasval = 1; goto fail; } }
#endif
        int ps = pin_slot(t);
        if (ps >= 0 && whole(o->slots[ps].v.f) >= 0) {        // pin = -1 => object disabled, no pin check
            int pin = whole(o->slots[ps].v.f);
            if      (strcmp(t->name, "AnalogInput") == 0)  { if (!pin_is_adc(pin)) { emsg = "pin is not an ADC-capable GPIO on this chip"; edet_name = o->name; edet_id = o->id; edet_slot = "pin"; edet_val = pin; edet_hasval = 1; goto fail; } }
            else if (strcmp(t->name, "AnalogOutput") == 0) {
                // AnalogOutput's pin is unused (the ESP32-S3 has no DAC), so any value is fine.
            }
            else                                           { if (!pin_is_dio(pin)) { emsg = "pin is not a valid digital GPIO on this chip"; edet_name = o->name; edet_id = o->id; edet_slot = "pin"; edet_val = pin; edet_hasval = 1; goto fail; } }
        }
        // Formula: the expression must compile. Validated here so a bad formula is
        // rejected with a column BEFORE commit; bd_formula recompiles it on bind.
        if (!strcmp(t->name, "Formula") && o->expr && o->expr[0]) {
            char feb[48]; int fcol = 0;
            const float fprm[EXPR_NPARAMS] = { o->slots[4].v.f, o->slots[5].v.f, o->slots[6].v.f, o->slots[7].v.f };
            expr_program_t *tp = expr_compile(o->expr, fprm, feb, sizeof feb, &fcol);
            if (!tp) { snprintf(fbuf, sizeof fbuf, "formula error: %s (col %d)", feb, fcol); emsg = fbuf; edet_name = o->name; edet_id = o->id; goto fail; }
            expr_free(tp);
        }
    }
    if (retained_count(np, NULL, NULL) > MAX_RETAINED) { emsg = "the scripts retain too many values (500 at most)"; goto fail; }
    // duplicate pin across objects
    for (uint16_t i = 0; i < np->obj_count; i++) {
        const obj_type_t *ti = obj_type_of(&np->objs[i]);
        int pi = pin_slot(ti); if (pi < 0) continue;
        if (strcmp(ti->name, "AnalogOutput") == 0) continue;   // unused pin: never conflicts
        int a = whole(np->objs[i].slots[pi].v.f);
        if (a < 0) continue;                                   // pin = -1 => disabled, never conflicts
        for (uint16_t j = i + 1; j < np->obj_count; j++) {
            const obj_type_t *tj = obj_type_of(&np->objs[j]);
            int pj = pin_slot(tj); if (pj < 0) continue;
            if (strcmp(tj->name, "AnalogOutput") == 0) continue;
            if (whole(np->objs[j].slots[pj].v.f) == a) { emsg = "two objects share a pin"; edet_name = np->objs[j].name; edet_id = np->objs[j].id; edet_slot = "pin"; edet_val = a; edet_hasval = 1; goto fail; }
        }
    }

    // unique BACnet instance within each group (AI/AV/BI/BO/BV), range 0..7
    {
        struct { int grp, inst; } used[MAX_OBJS];
        int nu = 0;
        for (uint16_t i = 0; i < np->obj_count; i++) {
            const obj_type_t *t = obj_type_of(&np->objs[i]);
            int grp = -1; const char *sl = NULL;
            if      (!strcmp(t->name, "BACnetAV"))     { grp = 0; sl = "inst"; }
            else if (!strcmp(t->name, "BACnetBV"))     { grp = 1; sl = "inst"; }
            else if (!strcmp(t->name, "AnalogInput"))  { grp = 2; sl = "aiInst"; }
            else if (!strcmp(t->name, "BinaryInput"))  { grp = 3; sl = "biInst"; }
            else if (!strcmp(t->name, "BinaryOutput")) { grp = 4; sl = "boInst"; }
            else if (!strcmp(t->name, "AnalogOutput")) { grp = 5; sl = "aoInst"; }
#ifdef ESP_ENGINE_BOARD_IO
            else if (!strcmp(t->name, "UniversalInput"))    { grp = 2; sl = "aiInst"; }
            else if (!strcmp(t->name, "UniversalContact"))  { grp = 3; sl = "biInst"; }
            else if (!strcmp(t->name, "BoardBinaryOutput")) { grp = 4; sl = "boInst"; }
            else if (!strcmp(t->name, "BoardAnalogOutput")) { grp = 5; sl = "aoInst"; }
#endif
            if (grp < 0) continue;
            int si = slot_index(t, sl);
            if (si < 0) continue;
            int inst = whole(np->objs[i].slots[si].v.f);
            if (inst < 0) continue;                       // -1 = not mapped to BACnet
            if (inst > bac_max_inst(grp)) { emsg = (grp == 5) ? BAC_AO_RANGE_ERR : BAC_RANGE_ERR; edet_name = np->objs[i].name; edet_id = np->objs[i].id; edet_slot = sl; edet_val = inst; edet_hasval = 1; goto fail; }
            for (int k = 0; k < nu; k++)
                if (used[k].grp == grp && used[k].inst == inst) { emsg = "two objects share a BACnet instance"; edet_name = np->objs[i].name; edet_id = np->objs[i].id; edet_slot = sl; edet_val = inst; edet_hasval = 1; goto fail; }
            used[nu].grp = grp; used[nu].inst = inst; nu++;
        }
    }

    // links: same element-at-a-time strategy
    const char *links = top_value(json, end, "links");
    if (links) {
        if (*links != '[') { emsg = "invalid JSON"; goto fail; }
        const char *p = links + 1;
        while (1) {
            p = sk_ws(p, end);
            if (p >= end) { emsg = "invalid JSON"; goto fail; }
            if (*p == ']') break;
            if (*p != '{') { emsg = "invalid JSON"; goto fail; }
            const char *ee = sk_span(p, end);
            if (!ee) { emsg = "invalid JSON"; goto fail; }
            if (np->link_count >= MAX_LINKS) { emsg = "too many links"; goto fail; }
            cJSON *jl = cJSON_ParseWithLength(p, (size_t)(ee - p));
            if (!jl) { emsg = "invalid JSON"; goto fail; }
            const char *e2 = parse_link(np, jl);
            cJSON_Delete(jl);
            if (e2) { emsg = e2; goto fail; }
            np->link_count++;
            p = sk_ws(ee, end);
            if (p < end && *p == ',') p++;
        }
    }

    compute_exec(np);

    // hot-swap under lock
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (rev >= 0 && (uint32_t)rev != s_rev) {
        xSemaphoreGive(s_lock);
        free_program(np);
        if (err) snprintf(err, errlen, "the program changed since it was read");
        return ESP_ERR_INVALID_STATE;
    }
    program_t *old = s_prog;
    if (old && keep) swap_keep(old, np);
    else {
        for (uint16_t i = 0; old && i < np->obj_count; i++) {      // a script's retained values outlive a new download
            obj_inst_t *n = &np->objs[i], *o = n->script ? find_obj(old, n->id) : NULL;
            if (o && o->script && !strcmp(o->script->name, n->script->name)) script_replace(n, o);
        }
        if (old) objects_unbind(old);
        objects_bind(np);
        if (s_boot_retained) restore_retained(np, s_boot_retained);
    }
    s_prog = np;
    xSemaphoreGive(s_lock);
    free_program(old);                      // frees old objects' expr strings + struct

    bacnet_bridge_apply_from_program(np);   // (re)configure BACnet from BACnetServer obj
    net_remote_apply_from_program(np);      // (re)snapshot RemoteInput/RemoteOutput targets
    persist_schedule();
    ESP_LOGI(TAG, "program %s: %u objects, %u links", keep ? "updated" : "applied", np->obj_count, np->link_count);
    return ESP_OK;

fail:
    if (err && errlen) {
        int k = snprintf(err, errlen, "%s", emsg);
        if (k < 0) k = 0;
        if (edet_name && (size_t)k < errlen) {
            if (edet_slot && edet_hasval)
                snprintf(err + k, errlen - k, " on \"%s\" (id %d, slot %s=%lld)", edet_name, edet_id, edet_slot, edet_val);
            else if (edet_slot)
                snprintf(err + k, errlen - k, " on \"%s\" (id %d, slot %s)", edet_name, edet_id, edet_slot);
            else
                snprintf(err + k, errlen - k, " on \"%s\" (id %d)", edet_name, edet_id);
        }
    }
    ESP_LOGW(TAG, "apply rejected: %s", (err && err[0]) ? err : emsg);
    // np was never bound (o->hw all NULL), but parse_object may have strdup'd o->expr
    // on the objects it read -- free_program releases those so a rejection doesn't leak.
    free_program(np);
    return ESP_FAIL;
}

esp_err_t engine_apply_json(const char *json, size_t len, char *err, size_t errlen) {
    return apply_json(json, len, false, -1, err, errlen);
}
esp_err_t engine_update_json(const char *json, size_t len, long long rev, char *err, size_t errlen) {
    return apply_json(json, len, true, rev, err, errlen);
}
uint32_t engine_rev(void) { return s_rev; }

// --------------------------------------------------------------------------
// clear / scan period / console
// --------------------------------------------------------------------------
esp_err_t engine_clear(void) {
    // Pin the program to INTERNAL SRAM. With PSRAM enabled (S3 N16R8) the default
    // allocator would place this >32 KB struct in slow PSRAM, and the scan reads/
    // writes it every cycle -- keep the real-time path on fast on-chip RAM. On
    // targets without PSRAM, MALLOC_CAP_INTERNAL is simply the normal heap.
    program_t *np = heap_caps_calloc(1, sizeof(program_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!np) np = calloc(1, sizeof(program_t));   // internal full (e.g. a near-max program being double-buffered during apply): fall back to any RAM (incl. PSRAM) so the edit still succeeds
    if (!np) return ESP_ERR_NO_MEM;
    np->scan_ms = engine_get_scan_ms();
    compute_exec(np);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    program_t *old = s_prog;
    if (old) objects_unbind(old);
    s_prog = np;
    xSemaphoreGive(s_lock);
    free_program(old);                      // frees old objects' expr strings + struct
    bacnet_bridge_apply_from_program(np);   // no BACnetServer -> stops the server
    net_remote_apply_from_program(np);      // no RemoteInput/Output -> clears targets
    persist_schedule();
    return ESP_OK;
}

// If (id, si) is the destination of a wiresheet link, return that link; else NULL.
// An IN slot driven by a link is overwritten every scan, so an external write to it
// (RemoteOutput, dashboard, BACnet via /api/slot) would silently lose the fight --
// we reject such writes instead, naming the link source for debuggability.
static const link_t *link_into(program_t *p, uint16_t id, int si) {
    if (p) for (uint16_t l = 0; l < p->link_count; l++)
        if (p->links[l].dst_obj == id && p->links[l].dst_slot == (uint8_t)si) return &p->links[l];
    return NULL;
}

// Format "'<slot>' on '<obj>' is driven by a link from '<srcObj>.<srcSlot>' ...".
static void link_conflict_msg(program_t *p, obj_inst_t *o, const obj_type_t *t, int si,
                              const link_t *lk, char *err, size_t errlen) {
    if (!err || !errlen) return;
    obj_inst_t *src = find_obj(p, lk->src_obj);
    const obj_type_t *st = src ? obj_type_of(src) : NULL;
    const char *ssn = (st && lk->src_slot < st->slot_count) ? st->slots[lk->src_slot].name : "?";
    snprintf(err, errlen, "'%s' on '%s' is driven by a link from '%s.%s' - remove the link to command it",
             t->slots[si].name, o->name, src ? src->name : "?", ssn);
}

// Apply one slot value on a live object (s_lock held). Re-binds HW and re-applies
// the BACnet + remote bridges WHILE holding the lock, so a concurrent apply/clear
// can't swap out and free s_prog under us (a real use-after-free once the engine
// and the API run on separate cores). The bridges only read the program and never
// call back into the engine, so they can't deadlock on s_lock.
static void apply_slot_locked(obj_inst_t *o, const obj_type_t *t, int si, double value) {
    if (t->slots[si].type == VT_BOOL) o->slots[si].v.b = (value != 0);
    else                              o->slots[si].v.f = (float)value;
    if (o->script) return;                 // read by the next scan; nothing else depends on it
    if (t->unbind) t->unbind(o);           // a config change may need a HW re-bind
    if (t->bind)   t->bind(o);
    bacnet_bridge_apply_from_program(s_prog);
    net_remote_apply_from_program(s_prog);
}

esp_err_t engine_set_slot(uint16_t id, const char *slot, double value, char *err, size_t errlen) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
    obj_inst_t *o = s_prog ? find_obj(s_prog, id) : NULL;
    if (!o) { if (err) snprintf(err, errlen, "object not found"); xSemaphoreGive(s_lock); return ESP_FAIL; }
    const obj_type_t *t = obj_type_of(o);
    int si = slot_index(t, slot);
    if (si < 0 || t->slots[si].dir == DIR_OUT) {
        if (err) snprintf(err, errlen, "no settable slot '%s'", slot ? slot : "");
        xSemaphoreGive(s_lock); return ESP_FAIL;
    }
    const link_t *lk = link_into(s_prog, id, si);
    if (lk) { link_conflict_msg(s_prog, o, t, si, lk, err, errlen); xSemaphoreGive(s_lock); return ESP_FAIL; }
    apply_slot_locked(o, t, si, value);
    xSemaphoreGive(s_lock);
    persist_schedule();
    return ESP_OK;
}

// Same, addressing the slot by index (used by RemoteOutput writes over /api/slot).
esp_err_t engine_set_slot_idx(uint16_t id, int idx, double value, char *err, size_t errlen) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
    obj_inst_t *o = s_prog ? find_obj(s_prog, id) : NULL;
    if (!o) { if (err) snprintf(err, errlen, "object not found"); xSemaphoreGive(s_lock); return ESP_FAIL; }
    const obj_type_t *t = obj_type_of(o);
    if (!t || idx < 0 || idx >= t->slot_count || t->slots[idx].dir == DIR_OUT) {
        if (err) snprintf(err, errlen, "no settable slot idx %d", idx);
        xSemaphoreGive(s_lock); return ESP_FAIL;
    }
    const link_t *lk = link_into(s_prog, id, idx);
    if (lk) { link_conflict_msg(s_prog, o, t, idx, lk, err, errlen); xSemaphoreGive(s_lock); return ESP_FAIL; }
    apply_slot_locked(o, t, idx, value);
    xSemaphoreGive(s_lock);
    persist_schedule();
    return ESP_OK;
}

// Live-edit a Formula object's expression. Compile + copy the string OUTSIDE the lock
// (so a bad expression is rejected with its column and nothing mutates on failure),
// then swap o->expr + o->hw under the scan lock -- the scan holds s_lock across
// run_scan, so the old compiled program is never freed mid-eval on the other core.
esp_err_t engine_set_expr(uint16_t id, const char *expr, char *err, size_t errlen) {
    if (!expr) expr = "";
    size_t n = strlen(expr);
    if (n > EXPR_MAX_SRC) { if (err) snprintf(err, errlen, "formula too long (max %d)", EXPR_MAX_SRC); return ESP_FAIL; }
    // Fetch the object's current params (a..d) under a brief lock so the compile
    // below (outside the scan lock) can substitute them; also verify it is a Formula.
    float prm[EXPR_NPARAMS] = {0};
    {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        obj_inst_t *o0 = s_prog ? find_obj(s_prog, id) : NULL;
        const obj_type_t *t0 = o0 ? obj_type_of(o0) : NULL;
        if (!o0 || !t0 || strcmp(t0->name, "Formula") != 0) {
            xSemaphoreGive(s_lock);
            if (err) snprintf(err, errlen, "object %u is not a Formula", (unsigned)id);
            return ESP_FAIL;
        }
        prm[0]=o0->slots[4].v.f; prm[1]=o0->slots[5].v.f; prm[2]=o0->slots[6].v.f; prm[3]=o0->slots[7].v.f;
        xSemaphoreGive(s_lock);
    }

    expr_program_t *tp = NULL;   // compiled program (NULL for an empty formula)
    char           *dup = NULL;  // owned copy of the source
    if (n > 0) {
        char feb[48]; int fcol = 0;
        tp = expr_compile(expr, prm, feb, sizeof feb, &fcol);
        if (!tp) { if (err) snprintf(err, errlen, "formula error: %s (col %d)", feb, fcol); return ESP_FAIL; }
        dup = malloc(n + 1);
        if (!dup) { expr_free(tp); if (err) snprintf(err, errlen, "out of memory"); return ESP_ERR_NO_MEM; }
        memcpy(dup, expr, n); dup[n] = 0;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    obj_inst_t *o = s_prog ? find_obj(s_prog, id) : NULL;
    const obj_type_t *t = o ? obj_type_of(o) : NULL;
    if (!o || !t || strcmp(t->name, "Formula") != 0) {
        xSemaphoreGive(s_lock);
        if (tp) expr_free(tp);
        free(dup);
        if (err) snprintf(err, errlen, "object %u is not a Formula", (unsigned)id);
        return ESP_FAIL;
    }
    if (o->hw)   expr_free((expr_program_t *)o->hw);
    free(o->expr);
    o->expr = dup;        // may be NULL (empty formula)
    o->hw   = tp;         // may be NULL (empty formula -> out holds 0)
    o->state[4] = 0.0f;   // force a recompute on the next scan
    xSemaphoreGive(s_lock);
    persist_schedule();
    return ESP_OK;
}

// Read one live slot value, addressed by index (idx>=0) or by name (idx<0). Fills
// the resolved slot + object names so a caller can surface/verify a binding.
bool engine_read_slot(uint16_t id, int idx, const char *name,
                      float *v, bool *is_bool,
                      char *slot_out, size_t slot_len, char *obj_out, size_t obj_len) {
    bool found = false;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    obj_inst_t *o = s_prog ? find_obj(s_prog, id) : NULL;
    if (o) {
        const obj_type_t *t = obj_type_of(o);
        int si = (idx >= 0) ? idx : (t ? slot_index(t, name) : -1);
        if (t && si >= 0 && si < t->slot_count) {
            if (t->slots[si].type == VT_BOOL) { *is_bool = true;  *v = o->slots[si].v.b ? 1.0f : 0.0f; }
            else                              { *is_bool = false; *v = o->slots[si].v.f; }
            if (slot_out && slot_len) snprintf(slot_out, slot_len, "%s", t->slots[si].name);
            if (obj_out && obj_len)   snprintf(obj_out, obj_len, "%s", o->name);
            found = true;
        }
    }
    xSemaphoreGive(s_lock);
    return found;
}

// --------------------------------------------------------------------------
// live incremental structural edits (wiresheet add/delete between scans)
//
// These mutate the RUNNING program in place under s_lock, so every other object
// keeps its runtime state and HW -- unlike engine_apply_json, which rebuilds the
// whole program and restarts everything. The scan is paused for the brief mutation
// + exec-order recompute (the "small pause" on an add/delete). The bridges are
// re-applied on object add/delete (a new BACnetServer / RemoteInput changes their
// tables); links don't touch the bridges.
// --------------------------------------------------------------------------

// Which BACnet instance group an object type belongs to (-1 = none); *slot = the
// slot holding its instance number. Mirrors the groups validated in engine_apply_json.
static int bacnet_group(const obj_type_t *t, const char **slot) {
    if (!strcmp(t->name, "BACnetAV"))     { *slot = "inst";   return 0; }
    if (!strcmp(t->name, "BACnetBV"))     { *slot = "inst";   return 1; }
    if (!strcmp(t->name, "AnalogInput"))  { *slot = "aiInst"; return 2; }
    if (!strcmp(t->name, "BinaryInput"))  { *slot = "biInst"; return 3; }
    if (!strcmp(t->name, "BinaryOutput")) { *slot = "boInst"; return 4; }
    if (!strcmp(t->name, "AnalogOutput")) { *slot = "aoInst"; return 5; }
#ifdef ESP_ENGINE_BOARD_IO
    if (!strcmp(t->name, "UniversalInput"))    { *slot = "aiInst"; return 2; }
    if (!strcmp(t->name, "UniversalContact"))  { *slot = "biInst"; return 3; }
    if (!strcmp(t->name, "BoardBinaryOutput")) { *slot = "boInst"; return 4; }
    if (!strcmp(t->name, "BoardAnalogOutput")) { *slot = "aoInst"; return 5; }
#endif
    return -1;
}

// Validate a just-parsed object o (at p->objs[p->obj_count], not yet counted)
// against the objects already in p. Same rules as engine_apply_json, applied to the
// single new object. Returns NULL ok, else fills err and returns it.
static const char *validate_new_object(program_t *p, obj_inst_t *o, char *err, size_t errlen) {
    const obj_type_t *t = obj_type_of(o);
    if (!t) { snprintf(err, errlen, "unknown object type"); return err; }
    if (!strcmp(t->name, "Formula") && o->expr && o->expr[0]) {
        char feb[48]; int fcol = 0;
        const float fprm[EXPR_NPARAMS] = { o->slots[4].v.f, o->slots[5].v.f, o->slots[6].v.f, o->slots[7].v.f };
        expr_program_t *tp = expr_compile(o->expr, fprm, feb, sizeof feb, &fcol);
        if (!tp) { snprintf(err, errlen, "formula error: %s (col %d)", feb, fcol); return err; }
        expr_free(tp);
    }
    for (uint16_t j = 0; j < p->obj_count; j++) {
        if (strcmp(p->objs[j].name, o->name) == 0) { snprintf(err, errlen, "duplicate object name '%s'", o->name); return err; }
        if (p->objs[j].id == o->id)                { snprintf(err, errlen, "duplicate object id %u", (unsigned)o->id); return err; }
    }
#ifdef ESP_ENGINE_BOARD_IO
    { const char *be = board_ch_check(p, p->obj_count, o);
      if (be) { snprintf(err, errlen, "%s: '%s' ch %d", be, o->name, whole(o->slots[0].v.f)); return err; } }
#endif
    int ps = pin_slot(t);
    if (ps >= 0 && whole(o->slots[ps].v.f) >= 0) {   // pin = -1 => object disabled, no pin check
        int pin = whole(o->slots[ps].v.f);
        bool inert_ao = false;
        if (strcmp(t->name, "AnalogOutput") == 0) inert_ao = true;   // inert pin: never conflicts
        if (!inert_ao) {
            if      (strcmp(t->name, "AnalogInput") == 0) { if (!pin_is_adc(pin)) { snprintf(err, errlen, "pin %d is not an ADC-capable GPIO on this chip", pin); return err; } }
            else                                          { if (!pin_is_dio(pin)) { snprintf(err, errlen, "pin %d is not a valid digital GPIO on this chip", pin); return err; } }
            for (uint16_t j = 0; j < p->obj_count; j++) {
                const obj_type_t *tj = obj_type_of(&p->objs[j]);
                int pj = pin_slot(tj); if (pj < 0) continue;
                if (strcmp(tj->name, "AnalogOutput") == 0) continue;
                if (whole(p->objs[j].slots[pj].v.f) == pin) { snprintf(err, errlen, "pin %d is already used by '%s'", pin, p->objs[j].name); return err; }
            }
        }
    }
    const char *isl = NULL;
    int grp = bacnet_group(t, &isl);
    if (grp >= 0) {
        int si = slot_index(t, isl);
        if (si >= 0) {
            int inst = whole(o->slots[si].v.f);
            if (inst >= 0) {
                if (inst > bac_max_inst(grp)) { snprintf(err, errlen, "%s", (grp == 5) ? BAC_AO_RANGE_ERR : BAC_RANGE_ERR); return err; }
                for (uint16_t j = 0; j < p->obj_count; j++) {
                    const obj_type_t *tj = obj_type_of(&p->objs[j]);
                    const char *jsl = NULL; int gj = bacnet_group(tj, &jsl);
                    if (gj != grp) continue;
                    int sj = slot_index(tj, jsl); if (sj < 0) continue;
                    if (whole(p->objs[j].slots[sj].v.f) == inst) { snprintf(err, errlen, "BACnet instance %d already used by '%s'", inst, p->objs[j].name); return err; }
                }
            }
        }
    }
    return NULL;
}

esp_err_t engine_add_object(struct cJSON *jo, char *err, size_t errlen) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (!s_prog) { snprintf(err, errlen, "no program"); xSemaphoreGive(s_lock); return ESP_FAIL; }
    if (s_prog->obj_count >= MAX_OBJS) { snprintf(err, errlen, "object limit reached (%d)", MAX_OBJS); xSemaphoreGive(s_lock); return ESP_FAIL; }
    const char *pe = parse_object(s_prog, jo);          // writes into objs[obj_count], no increment
    if (pe) { snprintf(err, errlen, "%s", pe); xSemaphoreGive(s_lock); return ESP_FAIL; }
    obj_inst_t *o = &s_prog->objs[s_prog->obj_count];
    if (o->script && retained_count(s_prog, NULL, NULL) + script_retained(o->script->prog) > MAX_RETAINED) {
        snprintf(err, errlen, "the scripts retain too many values (%d at most)", MAX_RETAINED); xSemaphoreGive(s_lock); return ESP_FAIL; }
    if (validate_new_object(s_prog, o, err, errlen)) { if (o->expr) { free(o->expr); o->expr = NULL; } xSemaphoreGive(s_lock); return ESP_FAIL; }
    s_prog->obj_count++;
    const obj_type_t *t = obj_type_of(o);
    if (t && t->bind) t->bind(o);                       // HW setup for just this object
    compute_exec(s_prog);
    bacnet_bridge_apply_from_program(s_prog);
    net_remote_apply_from_program(s_prog);
    xSemaphoreGive(s_lock);
    persist_schedule();
    return ESP_OK;
}

esp_err_t engine_del_object(uint16_t id, char *err, size_t errlen) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (!s_prog) { snprintf(err, errlen, "no program"); xSemaphoreGive(s_lock); return ESP_FAIL; }
    int idx = -1;
    for (uint16_t i = 0; i < s_prog->obj_count; i++) if (s_prog->objs[i].id == id) { idx = i; break; }
    if (idx < 0) { snprintf(err, errlen, "object %u not found", (unsigned)id); xSemaphoreGive(s_lock); return ESP_FAIL; }
    obj_inst_t *o = &s_prog->objs[idx];
    const obj_type_t *t = obj_type_of(o);
    if (t && t->unbind) t->unbind(o);                   // release this object's HW
    if (o->expr) { free(o->expr); o->expr = NULL; }     // Formula source (unbind no longer frees it)
    // drop every link that touches this object (compact in place)
    uint16_t w = 0;
    for (uint16_t r = 0; r < s_prog->link_count; r++) {
        if (s_prog->links[r].src_obj == id || s_prog->links[r].dst_obj == id) continue;
        if (w != r) s_prog->links[w] = s_prog->links[r];
        w++;
    }
    s_prog->link_count = w;
    // remove the object (shift the tail down; moved structs keep their HW handles)
    for (uint16_t i = (uint16_t)idx; i + 1 < s_prog->obj_count; i++) s_prog->objs[i] = s_prog->objs[i + 1];
    s_prog->obj_count--;
    compute_exec(s_prog);
    bacnet_bridge_apply_from_program(s_prog);
    net_remote_apply_from_program(s_prog);
    xSemaphoreGive(s_lock);
    persist_schedule();
    return ESP_OK;
}

esp_err_t engine_add_link(struct cJSON *jl, char *err, size_t errlen) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (!s_prog) { snprintf(err, errlen, "no program"); xSemaphoreGive(s_lock); return ESP_FAIL; }
    if (s_prog->link_count >= MAX_LINKS) { snprintf(err, errlen, "link limit reached (%d)", MAX_LINKS); xSemaphoreGive(s_lock); return ESP_FAIL; }
    const char *pe = parse_link(s_prog, jl);            // full validation (dirs, type, already-linked)
    if (pe) { snprintf(err, errlen, "%s", pe); xSemaphoreGive(s_lock); return ESP_FAIL; }
    s_prog->link_count++;                               // exec order unchanged, but the scan link index must be rebuilt
    compute_exec(s_prog);
    xSemaphoreGive(s_lock);
    persist_schedule();
    return ESP_OK;
}

// Delete the link feeding (dst_id, dst_slot) -- an IN slot has at most one link, so
// the destination identifies it uniquely.
esp_err_t engine_del_link(uint16_t dst_id, const char *dst_slot, char *err, size_t errlen) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (!s_prog) { snprintf(err, errlen, "no program"); xSemaphoreGive(s_lock); return ESP_FAIL; }
    obj_inst_t *d = find_obj(s_prog, dst_id);
    if (!d) { snprintf(err, errlen, "object %u not found", (unsigned)dst_id); xSemaphoreGive(s_lock); return ESP_FAIL; }
    int di = slot_index(obj_type_of(d), dst_slot);
    int found = -1;
    for (uint16_t i = 0; i < s_prog->link_count; i++)
        if (s_prog->links[i].dst_obj == dst_id && s_prog->links[i].dst_slot == (uint8_t)di) { found = (int)i; break; }
    if (found < 0) { snprintf(err, errlen, "link not found"); xSemaphoreGive(s_lock); return ESP_FAIL; }
    for (uint16_t i = (uint16_t)found; i + 1 < s_prog->link_count; i++) s_prog->links[i] = s_prog->links[i + 1];
    s_prog->link_count--;
    compute_exec(s_prog);                               // rebuild the scan link index
    xSemaphoreGive(s_lock);
    persist_schedule();
    return ESP_OK;
}

esp_err_t engine_move_object(uint16_t id, int x, int y, char *err, size_t errlen) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
    obj_inst_t *o = s_prog ? find_obj(s_prog, id) : NULL;
    if (!o) { snprintf(err, errlen, "object %u not found", (unsigned)id); xSemaphoreGive(s_lock); return ESP_FAIL; }
    o->x = (int16_t)x; o->y = (int16_t)y;
    xSemaphoreGive(s_lock);
    persist_schedule();
    return ESP_OK;
}

esp_err_t engine_rename_object(uint16_t id, const char *name, char *err, size_t errlen) {
    if (!name || !name[0]) { snprintf(err, errlen, "empty name"); return ESP_FAIL; }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    obj_inst_t *o = s_prog ? find_obj(s_prog, id) : NULL;
    if (!o) { snprintf(err, errlen, "object %u not found", (unsigned)id); xSemaphoreGive(s_lock); return ESP_FAIL; }
    for (uint16_t j = 0; j < s_prog->obj_count; j++)
        if (&s_prog->objs[j] != o && strcmp(s_prog->objs[j].name, name) == 0) { snprintf(err, errlen, "duplicate object name '%s'", name); xSemaphoreGive(s_lock); return ESP_FAIL; }
    strlcpy(o->name, name, sizeof(o->name));
    xSemaphoreGive(s_lock);
    persist_schedule();
    return ESP_OK;
}

uint32_t engine_get_scan_ms(void) {
    uint32_t m = 50;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_prog) m = s_prog->scan_ms;
    xSemaphoreGive(s_lock);
    return m;
}
esp_err_t engine_set_scan_ms(uint32_t ms) {
    if (ms < 10) ms = 10;
    if (ms > 60000) ms = 60000;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_prog) s_prog->scan_ms = ms;
    xSemaphoreGive(s_lock);
    persist_schedule();
    return ESP_OK;
}

int  engine_obj_count(void) {
    int n = 0; xSemaphoreTake(s_lock, portMAX_DELAY); if (s_prog) n = s_prog->obj_count; xSemaphoreGive(s_lock); return n;
}
void engine_dump(void) { char *j = engine_program_json(); if (j) { printf("%s\n", j); free(j); } }

// --------------------------------------------------------------------------
// init
// --------------------------------------------------------------------------
void engine_init(void) {
    s_lock = xSemaphoreCreateMutex();
    objects_init();
    net_remote_init();   // peer fetch/write task + manual-peer store (before the saved
                         // program is applied, so its RemoteInput/Output targets register)

    s_prog = calloc(1, sizeof(program_t));
    if (s_prog) { s_prog->scan_ms = 50; compute_exec(s_prog); }

    // Pin the scan to its own core on dual-core parts (no-op on the single-core
    // host build); keeps the control loop off the core running Wi-Fi / lwIP / httpd.
    xTaskCreatePinnedToCore(scan_task, "engine_scan", 6144, NULL, 5, NULL, CORE_ENGINE);

    // Debounced NVS writer, created BEFORE the boot-load below so its persist_schedule()
    // has a task to poke: coalesces a burst of edits into one flash write 1 s after they
    // stop. Background priority on the network core; never runs on the scan core.
    xTaskCreatePinnedToCore(persist_task, "engine_persist", 6144, NULL, 3, &s_persist_task, CORE_NET);

    char *json = NULL; size_t sz = 0;
    if (load_blob(NVS_RETAIN, &json, &sz) == ESP_OK) { s_boot_retained = cJSON_Parse(json); free(json); json = NULL; }
    if (load_blob(NVS_KEY, &json, &sz) == ESP_OK && json) {
        char errbuf[224];
        if (engine_apply_json(json, sz, errbuf, sizeof(errbuf)) != ESP_OK)
            ESP_LOGW(TAG, "saved program rejected: %s", errbuf);
        else
            ESP_LOGI(TAG, "loaded saved program from NVS");
        free(json);
    } else {
        ESP_LOGI(TAG, "no saved program; starting empty");
    }
    cJSON_Delete(s_boot_retained);
    s_boot_retained = NULL;
#ifndef ESP_ENGINE_HOST_PORT
    esp_register_shutdown_handler(engine_save_retained);   // a restart loses nothing; only a power cut can
#endif

    bacnet_bridge_apply_from_program(s_prog);
}
