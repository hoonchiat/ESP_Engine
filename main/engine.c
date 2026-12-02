// engine.c - control-engine runtime: scan task, persistence, JSON, validation.
#include "engine.h"
#include "objects.h"
#include "bacnet_bridge.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "cJSON.h"

static const char *TAG = "engine";
static const char *NVS_NS  = "program";
static const char *NVS_KEY = "graph";

static program_t       *s_prog = NULL;      // active program (heap)
static SemaphoreHandle_t s_lock = NULL;
static volatile uint32_t s_scan_us = 0;     // last scan-cycle duration (microseconds)

// --------------------------------------------------------------------------
// helpers
// --------------------------------------------------------------------------
static obj_inst_t *find_obj(program_t *p, uint16_t id) {
    for (uint16_t i = 0; i < p->obj_count; i++) if (p->objs[i].id == id) return &p->objs[i];
    return NULL;
}

static void init_obj_slots(obj_inst_t *o) {
    const obj_type_t *t = obj_type(o->type);
    if (!t) return;
    for (int i = 0; i < t->slot_count; i++) {
        o->slots[i].type = t->slots[i].type;
        if (t->slots[i].type == VT_BOOL) o->slots[i].v.b = (t->slots[i].def != 0.0f);
        else                             o->slots[i].v.f = t->slots[i].def;
    }
}

// Execution order: category INPUT -> CONTROL -> OUTPUT, then `order` within each.
static void compute_exec(program_t *p) {
    uint16_t n = 0;
    for (int cat = CAT_INPUT; cat <= CAT_OUTPUT; cat++) {
        uint16_t start = n;
        for (uint16_t i = 0; i < p->obj_count; i++) {
            const obj_type_t *t = obj_type(p->objs[i].type);
            if (t && (int)t->category == cat) p->exec[n++] = (uint8_t)i;
        }
        for (uint16_t a = start + 1; a < n; a++) {           // insertion sort by order
            uint8_t key = p->exec[a], ko = p->objs[key].order;
            int b = (int)a - 1;
            while (b >= (int)start && p->objs[p->exec[b]].order > ko) { p->exec[b+1] = p->exec[b]; b--; }
            p->exec[b+1] = key;
        }
    }
}

static void run_scan(program_t *p, float dt) {
    for (uint16_t k = 0; k < p->obj_count; k++) {
        obj_inst_t *o = &p->objs[p->exec[k]];
        o->in_driven = 0;
        for (uint16_t l = 0; l < p->link_count; l++) {       // refresh linked inputs
            if (p->links[l].dst_obj == o->id) {
                obj_inst_t *src = find_obj(p, p->links[l].src_obj);
                if (src) {
                    o->slots[p->links[l].dst_slot].v = src->slots[p->links[l].src_slot].v;
                    o->in_driven |= (uint16_t)(1u << p->links[l].dst_slot);
                }
            }
        }
        const obj_type_t *t = obj_type(o->type);
        if (t && t->eval) t->eval(o, dt);
    }
}

static void scan_task(void *arg) {
    (void)arg;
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
static esp_err_t save_blob(const char *json, size_t len) {
    nvs_handle_t h;
    esp_err_t e = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (e != ESP_OK) return e;
    e = nvs_set_blob(h, NVS_KEY, json, len);
    if (e == ESP_OK) e = nvs_commit(h);
    nvs_close(h);
    return e;
}
static esp_err_t load_blob(char **out, size_t *out_len) {
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return ESP_FAIL;
    size_t sz = 0;
    if (nvs_get_blob(h, NVS_KEY, NULL, &sz) != ESP_OK || sz == 0) { nvs_close(h); return ESP_FAIL; }
    char *buf = malloc(sz + 1);
    if (!buf) { nvs_close(h); return ESP_ERR_NO_MEM; }
    esp_err_t e = nvs_get_blob(h, NVS_KEY, buf, &sz);
    nvs_close(h);
    if (e != ESP_OK) { free(buf); return e; }
    buf[sz] = '\0';
    *out = buf; *out_len = sz;
    return ESP_OK;
}

static void persist_current(void) {
    char *c = engine_program_json();
    if (c) {
        if (save_blob(c, strlen(c)) != ESP_OK) ESP_LOGW(TAG, "persist failed");
        free(c);
    }
}

// --------------------------------------------------------------------------
// serialization
// --------------------------------------------------------------------------
char *engine_program_json(void) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "scan_ms", s_prog ? s_prog->scan_ms : 50);
    cJSON *oa = cJSON_AddArrayToObject(root, "objects");
    if (s_prog) for (uint16_t i = 0; i < s_prog->obj_count; i++) {
        obj_inst_t *o = &s_prog->objs[i];
        const obj_type_t *t = obj_type(o->type);
        if (!t) continue;
        cJSON *j = cJSON_CreateObject();
        cJSON_AddNumberToObject(j, "id", o->id);
        cJSON_AddStringToObject(j, "type", t->name);
        cJSON_AddStringToObject(j, "name", o->name);
        cJSON_AddNumberToObject(j, "order", o->order);
        cJSON_AddNumberToObject(j, "x", o->x);
        cJSON_AddNumberToObject(j, "y", o->y);
        cJSON *sl = cJSON_AddObjectToObject(j, "slots");
        for (int s = 0; s < t->slot_count; s++) {
            if (t->slots[s].dir == DIR_OUT) continue;        // persist config + in only
            if (t->slots[s].type == VT_BOOL) cJSON_AddBoolToObject(sl, t->slots[s].name, o->slots[s].v.b);
            else                             cJSON_AddNumberToObject(sl, t->slots[s].name, o->slots[s].v.f);
        }
        cJSON_AddItemToArray(oa, j);
    }
    cJSON *la = cJSON_AddArrayToObject(root, "links");
    if (s_prog) for (uint16_t i = 0; i < s_prog->link_count; i++) {
        link_t *lk = &s_prog->links[i];
        obj_inst_t *src = find_obj(s_prog, lk->src_obj);
        obj_inst_t *dst = find_obj(s_prog, lk->dst_obj);
        const obj_type_t *ts = src ? obj_type(src->type) : NULL;
        const obj_type_t *td = dst ? obj_type(dst->type) : NULL;
        if (!ts || !td) continue;
        cJSON *j = cJSON_CreateObject();
        cJSON_AddNumberToObject(j, "src", lk->src_obj);
        cJSON_AddStringToObject(j, "srcSlot", ts->slots[lk->src_slot].name);
        cJSON_AddNumberToObject(j, "dst", lk->dst_obj);
        cJSON_AddStringToObject(j, "dstSlot", td->slots[lk->dst_slot].name);
        cJSON_AddItemToArray(la, j);
    }
    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    xSemaphoreGive(s_lock);
    return out;
}

char *engine_live_json(void) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
    cJSON *arr = cJSON_CreateArray();
    cJSON *scan = cJSON_CreateObject();                      // meta: actual scan-cycle time
    cJSON_AddNumberToObject(scan, "id", -1);
    cJSON_AddStringToObject(scan, "slot", "scan_us");
    cJSON_AddNumberToObject(scan, "v", s_scan_us);
    cJSON_AddItemToArray(arr, scan);
    if (s_prog) for (uint16_t i = 0; i < s_prog->obj_count; i++) {
        obj_inst_t *o = &s_prog->objs[i];
        const obj_type_t *t = obj_type(o->type);
        if (!t) continue;
        for (int s = 0; s < t->slot_count; s++) {
            if (t->slots[s].dir == DIR_CONFIG) continue;     // config is static; skip
            cJSON *j = cJSON_CreateObject();
            cJSON_AddNumberToObject(j, "id", o->id);
            cJSON_AddStringToObject(j, "slot", t->slots[s].name);
            if (t->slots[s].type == VT_BOOL) cJSON_AddBoolToObject(j, "v", o->slots[s].v.b);
            else                             cJSON_AddNumberToObject(j, "v", o->slots[s].v.f);
            cJSON_AddItemToArray(arr, j);
        }
    }
    char *out = cJSON_PrintUnformatted(arr);
    cJSON_Delete(arr);
    xSemaphoreGive(s_lock);
    return out;
}

// --------------------------------------------------------------------------
// apply (parse + validate + persist + hot-swap)
// --------------------------------------------------------------------------
esp_err_t engine_apply_json(const char *json, size_t len, char *err, size_t errlen) {
    const char *emsg = "error";
    cJSON *root = cJSON_ParseWithLength(json, len);
    if (!root) { if (err) snprintf(err, errlen, "invalid JSON"); return ESP_FAIL; }

    program_t *np = calloc(1, sizeof(program_t));
    if (!np) { cJSON_Delete(root); if (err) snprintf(err, errlen, "out of memory"); return ESP_ERR_NO_MEM; }
    np->scan_ms = 50;

    cJSON *sm = cJSON_GetObjectItem(root, "scan_ms");
    if (cJSON_IsNumber(sm)) { int v = (int)sm->valuedouble; if (v < 10) v = 10; if (v > 60000) v = 60000; np->scan_ms = v; }

    // objects
    cJSON *objs = cJSON_GetObjectItem(root, "objects"), *jo = NULL;
    if (objs && cJSON_IsArray(objs)) cJSON_ArrayForEach(jo, objs) {
        if (np->obj_count >= MAX_OBJS) { emsg = "too many objects"; goto fail; }
        obj_inst_t *o = &np->objs[np->obj_count];
        const char *tn = cJSON_GetStringValue(cJSON_GetObjectItem(jo, "type"));
        int ti = tn ? obj_type_index(tn) : -1;
        if (ti < 0) { emsg = "unknown object type"; goto fail; }
        o->type = (uint8_t)ti;
        const obj_type_t *t = obj_type(ti);

        cJSON *jid = cJSON_GetObjectItem(jo, "id");
        o->id = cJSON_IsNumber(jid) ? (uint16_t)jid->valuedouble : (uint16_t)(np->obj_count + 1);
        const char *nm = cJSON_GetStringValue(cJSON_GetObjectItem(jo, "name"));
        if (nm && nm[0]) strlcpy(o->name, nm, sizeof(o->name));
        else snprintf(o->name, sizeof(o->name), "%s_%u", t->name, (unsigned)o->id);

        cJSON *jord = cJSON_GetObjectItem(jo, "order"); o->order = cJSON_IsNumber(jord) ? (uint8_t)jord->valuedouble : 0;
        cJSON *jx = cJSON_GetObjectItem(jo, "x"); o->x = cJSON_IsNumber(jx) ? (int16_t)jx->valuedouble : 0;
        cJSON *jy = cJSON_GetObjectItem(jo, "y"); o->y = cJSON_IsNumber(jy) ? (int16_t)jy->valuedouble : 0;
        o->hw = NULL; o->hw2 = NULL; o->hw_aux = -1;
        memset(o->state, 0, sizeof(o->state));
        init_obj_slots(o);

        cJSON *sl = cJSON_GetObjectItem(jo, "slots"), *sv = NULL;
        if (sl && cJSON_IsObject(sl)) cJSON_ArrayForEach(sv, sl) {
            int si = slot_index(t, sv->string);
            if (si < 0 || t->slots[si].dir == DIR_OUT) continue;
            if (t->slots[si].type == VT_BOOL) o->slots[si].v.b = cJSON_IsTrue(sv) || (cJSON_IsNumber(sv) && sv->valuedouble != 0);
            else                              o->slots[si].v.f = (float)sv->valuedouble;
        }
        np->obj_count++;
    }

    // validate names, ids, pins
    for (uint16_t i = 0; i < np->obj_count; i++) {
        obj_inst_t *o = &np->objs[i];
        const obj_type_t *t = obj_type(o->type);
        for (uint16_t j = 0; j < i; j++) {
            if (strcmp(np->objs[j].name, o->name) == 0) { emsg = "duplicate object name"; goto fail; }
            if (np->objs[j].id == o->id)                { emsg = "duplicate object id";   goto fail; }
        }
        int ps = slot_index(t, "pin");
        if (ps >= 0) {
            int pin = (int)o->slots[ps].v.f;
            if (strcmp(t->name, "AnalogInput") == 0) { if (!pin_is_adc(pin)) { emsg = "AnalogInput pin must be GPIO0-6"; goto fail; } }
            else                                      { if (!pin_is_dio(pin)) { emsg = "invalid digital pin"; goto fail; } }
        }
    }
    // duplicate pin across objects
    for (uint16_t i = 0; i < np->obj_count; i++) {
        int pi = slot_index(obj_type(np->objs[i].type), "pin"); if (pi < 0) continue;
        int a = (int)np->objs[i].slots[pi].v.f;
        for (uint16_t j = i + 1; j < np->obj_count; j++) {
            int pj = slot_index(obj_type(np->objs[j].type), "pin"); if (pj < 0) continue;
            if ((int)np->objs[j].slots[pj].v.f == a) { emsg = "two objects share a pin"; goto fail; }
        }
    }

    // unique BACnet instance within each group (AI/AV/BI/BO/BV), range 0..7
    {
        struct { int grp, inst; } used[MAX_OBJS];
        int nu = 0;
        for (uint16_t i = 0; i < np->obj_count; i++) {
            const obj_type_t *t = obj_type(np->objs[i].type);
            int grp = -1; const char *sl = NULL;
            if      (!strcmp(t->name, "BACnetAV"))     { grp = 0; sl = "inst"; }
            else if (!strcmp(t->name, "BACnetBV"))     { grp = 1; sl = "inst"; }
            else if (!strcmp(t->name, "AnalogInput"))  { grp = 2; sl = "aiInst"; }
            else if (!strcmp(t->name, "BinaryInput"))  { grp = 3; sl = "biInst"; }
            else if (!strcmp(t->name, "BinaryOutput")) { grp = 4; sl = "boInst"; }
            else if (!strcmp(t->name, "AnalogOutput")) { grp = 5; sl = "aoInst"; }
            if (grp < 0) continue;
            int si = slot_index(t, sl);
            if (si < 0) continue;
            int inst = (int)np->objs[i].slots[si].v.f;
            if (inst < 0) continue;                       // -1 = not mapped to BACnet
            int maxinst = (grp == 5) ? 1 : 7;             // AO limited to the 2 DAC channels
            if (inst > maxinst) { emsg = (grp == 5) ? "AO instance must be 0-1" : "BACnet instance must be 0-7"; goto fail; }
            for (int k = 0; k < nu; k++)
                if (used[k].grp == grp && used[k].inst == inst) { emsg = "two objects share a BACnet instance"; goto fail; }
            used[nu].grp = grp; used[nu].inst = inst; nu++;
        }
    }

    // links
    cJSON *links = cJSON_GetObjectItem(root, "links"), *jl = NULL;
    if (links && cJSON_IsArray(links)) cJSON_ArrayForEach(jl, links) {
        if (np->link_count >= MAX_LINKS) { emsg = "too many links"; goto fail; }
        cJSON *js = cJSON_GetObjectItem(jl, "src"), *jd = cJSON_GetObjectItem(jl, "dst");
        const char *ss = cJSON_GetStringValue(cJSON_GetObjectItem(jl, "srcSlot"));
        const char *ds = cJSON_GetStringValue(cJSON_GetObjectItem(jl, "dstSlot"));
        if (!cJSON_IsNumber(js) || !cJSON_IsNumber(jd) || !ss || !ds) { emsg = "malformed link"; goto fail; }
        obj_inst_t *src = find_obj(np, (uint16_t)js->valuedouble);
        obj_inst_t *dst = find_obj(np, (uint16_t)jd->valuedouble);
        if (!src || !dst) { emsg = "link references missing object"; goto fail; }
        const obj_type_t *ts = obj_type(src->type), *td = obj_type(dst->type);
        int si = slot_index(ts, ss), di = slot_index(td, ds);
        if (si < 0 || di < 0) { emsg = "link references missing slot"; goto fail; }
        if (ts->slots[si].dir != DIR_OUT) { emsg = "link source must be an OUT slot"; goto fail; }
        if (td->slots[di].dir != DIR_IN)  { emsg = "link dest must be an IN slot"; goto fail; }
        if (ts->slots[si].type != td->slots[di].type) { emsg = "link type mismatch"; goto fail; }
        for (uint16_t k = 0; k < np->link_count; k++)
            if (np->links[k].dst_obj == dst->id && np->links[k].dst_slot == di) { emsg = "input slot already linked"; goto fail; }
        link_t *lk = &np->links[np->link_count++];
        lk->src_obj = src->id; lk->src_slot = (uint8_t)si;
        lk->dst_obj = dst->id; lk->dst_slot = (uint8_t)di;
    }

    cJSON_Delete(root);
    compute_exec(np);

    // hot-swap under lock
    xSemaphoreTake(s_lock, portMAX_DELAY);
    program_t *old = s_prog;
    if (old) objects_unbind(old);
    s_prog = np;
    objects_bind(np);
    xSemaphoreGive(s_lock);
    if (old) free(old);

    bacnet_bridge_apply_from_program(np);   // (re)configure BACnet from BACnetServer obj
    persist_current();
    ESP_LOGI(TAG, "program applied: %u objects, %u links", np->obj_count, np->link_count);
    return ESP_OK;

fail:
    if (err) snprintf(err, errlen, "%s", emsg);
    ESP_LOGW(TAG, "apply rejected: %s", emsg);
    free(np);
    cJSON_Delete(root);
    return ESP_FAIL;
}

// --------------------------------------------------------------------------
// clear / scan period / console
// --------------------------------------------------------------------------
esp_err_t engine_clear(void) {
    program_t *np = calloc(1, sizeof(program_t));
    if (!np) return ESP_ERR_NO_MEM;
    np->scan_ms = engine_get_scan_ms();
    compute_exec(np);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    program_t *old = s_prog;
    if (old) objects_unbind(old);
    s_prog = np;
    xSemaphoreGive(s_lock);
    if (old) free(old);
    bacnet_bridge_apply_from_program(np);   // no BACnetServer -> stops the server
    persist_current();
    return ESP_OK;
}

esp_err_t engine_set_slot(uint16_t id, const char *slot, double value, char *err, size_t errlen) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
    obj_inst_t *o = s_prog ? find_obj(s_prog, id) : NULL;
    if (!o) { if (err) snprintf(err, errlen, "object not found"); xSemaphoreGive(s_lock); return ESP_FAIL; }
    const obj_type_t *t = obj_type(o->type);
    int si = slot_index(t, slot);
    if (si < 0 || t->slots[si].dir == DIR_OUT) {
        if (err) snprintf(err, errlen, "no settable slot '%s'", slot ? slot : "");
        xSemaphoreGive(s_lock); return ESP_FAIL;
    }
    if (t->slots[si].type == VT_BOOL) o->slots[si].v.b = (value != 0);
    else                              o->slots[si].v.f = (float)value;
    if (t->unbind) t->unbind(o);           // a config change may need a HW re-bind
    if (t->bind)   t->bind(o);
    xSemaphoreGive(s_lock);

    bacnet_bridge_apply_from_program(s_prog);   // in case a BACnetServer config slot changed
    persist_current();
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
    persist_current();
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

    s_prog = calloc(1, sizeof(program_t));
    if (s_prog) { s_prog->scan_ms = 50; compute_exec(s_prog); }

    xTaskCreate(scan_task, "engine_scan", 4096, NULL, 5, NULL);

    char *json = NULL; size_t sz = 0;
    if (load_blob(&json, &sz) == ESP_OK && json) {
        char errbuf[64];
        if (engine_apply_json(json, sz, errbuf, sizeof(errbuf)) != ESP_OK)
            ESP_LOGW(TAG, "saved program rejected: %s", errbuf);
        else
            ESP_LOGI(TAG, "loaded saved program from NVS");
        free(json);
    } else {
        ESP_LOGI(TAG, "no saved program; starting empty");
    }

    bacnet_bridge_apply_from_program(s_prog);
}
