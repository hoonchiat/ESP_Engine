// engine_sim.c - runs an ESP_Engine program on a PC, faster than real time.
//
// The control engine is the firmware's own engine.c / objects.c / expr.c. Only the
// board points, BACnet store, clock and flash are replaced here.
//
//   engine_sim meta                 -> object catalogue as JSON
//   engine_sim run < request.json   -> result as JSON
//
// Request: {"program":{..}, "duration":s, "every":s,
//           "events":[{"t":s, "ui":[ch,value|null], "contact":[ch,bool],
//                      "bac":["AV"|"BV"|"AO"|"BO",inst,value|null], "slot":[id,"name",value]}],
//           "watch":[[id,"slot"],..]}
//   ui null = sensor fault. bac = a BMS write at priority 8, null = release.
//   Events must be sorted by time.
// Result:  {"ok":true,"exec":{..},"every":s,"samples":[[v,..],..]} or {"ok":false,"error":".."}
#include "engine.c"
#include "board_io.h"

// ---- RTOS, flash and network stand-ins: this program is single-threaded ----
SemaphoreHandle_t xSemaphoreCreateMutex(void) { return (SemaphoreHandle_t)1; }
BaseType_t xSemaphoreTake(SemaphoreHandle_t s, TickType_t t) { (void)s; (void)t; return 1; }
BaseType_t xSemaphoreGive(SemaphoreHandle_t s) { (void)s; return 1; }
BaseType_t xTaskCreatePinnedToCore(TaskFunction_t f, const char *n, uint32_t d, void *a, UBaseType_t p, TaskHandle_t *o, BaseType_t c) {
    (void)f; (void)n; (void)d; (void)a; (void)p; (void)o; (void)c; return 1; }
void vTaskDelayUntil(TickType_t *p, TickType_t i) { (void)p; (void)i; }
TickType_t xTaskGetTickCount(void) { return 0; }
uint32_t ulTaskNotifyTake(BaseType_t c, TickType_t t) { (void)c; (void)t; return 0; }
BaseType_t xTaskNotifyGive(TaskHandle_t h) { (void)h; return 1; }
int64_t esp_timer_get_time(void) { return 0; }
esp_err_t nvs_open(const char *a, nvs_open_mode_t b, nvs_handle_t *c) { (void)a; (void)b; (void)c; return ESP_FAIL; }
esp_err_t nvs_set_blob(nvs_handle_t h, const char *k, const void *v, size_t n) { (void)h; (void)k; (void)v; (void)n; return ESP_FAIL; }
esp_err_t nvs_get_blob(nvs_handle_t h, const char *k, void *v, size_t *n) { (void)h; (void)k; (void)v; (void)n; return ESP_FAIL; }
esp_err_t nvs_commit(nvs_handle_t h) { (void)h; return ESP_OK; }
void nvs_close(nvs_handle_t h) { (void)h; }
void *heap_caps_calloc(size_t n, size_t z, uint32_t c) { (void)c; return calloc(n, z); }
const char *esp_err_to_name(esp_err_t e) { (void)e; return "error"; }

// ---- simulated board ----
static float s_ui[BOARD_UI_COUNT + 1];
static bool  s_ui_fault[BOARD_UI_COUNT + 1], s_contact[BOARD_UI_COUNT + 1];
bool board_ui_read(int ch, ui_sig_t sig, float *v) {
    if (s_ui_fault[ch]) return false;
    if (sig == UI_SIG_4_20MA && s_ui[ch] < 3.6f) return false;   // broken loop
    *v = s_ui[ch];
    return true;
}
bool board_ui_contact(int ch) { return s_contact[ch]; }
void board_ao_write(int ch, float pct) { (void)ch; (void)pct; }  // read back from the object's out slot
void board_do_write(int ch, bool on)   { (void)ch; (void)on; }

// ---- simulated BACnet store: 16-level priority array, as in the firmware ----
typedef struct { float val[17]; bool set[17]; float def; } sim_pt_t;
static sim_pt_t s_pt[4][16];
static bool pt_ok(int pt, int i) { return pt >= 0 && pt < 4 && i >= 0 && i < 16; }
void bacnet_pub_ai(int i, float v) { (void)i; (void)v; }
void bacnet_pub_bi(int i, bool b)  { (void)i; (void)b; }
void bacnet_cmd(bac_pt_t pt, int i, int pr, float v, bool relinquish) {
    if (!pt_ok(pt, i) || pr < 1 || pr > 16) return;
    s_pt[pt][i].val[pr] = v; s_pt[pt][i].set[pr] = !relinquish;
}
void bacnet_relinquish_default(bac_pt_t pt, int i, float v) { if (pt_ok(pt, i)) s_pt[pt][i].def = v; }
int bacnet_active_priority(bac_pt_t pt, int i) {
    if (pt_ok(pt, i)) for (int p = 1; p <= 16; p++) if (s_pt[pt][i].set[p]) return p;
    return 0;
}
bool bacnet_effective_pt(bac_pt_t pt, int i, float *v) {
    if (!pt_ok(pt, i)) return false;
    int p = bacnet_active_priority(pt, i);
    *v = p ? s_pt[pt][i].val[p] : s_pt[pt][i].def;
    return true;
}
void bacnet_bridge_apply_from_program(program_t *p) { (void)p; }
bool bacnet_bridge_running(void) { return true; }

// --------------------------------------------------------------------------
static void print_meta(void) {
    static const char *CAT[] = { "input", "control", "output" }, *DIR[] = { "config", "in", "out" };
    printf("{\"version\":\"%s\",\"maxObjs\":%d,\"maxLinks\":%d,\"maxName\":%d,\"maxExpr\":%d,"
           "\"board\":{\"ui\":%d,\"ao\":%d,\"do\":%d},\"types\":[",
           ESP_ENGINE_VERSION, MAX_OBJS, MAX_LINKS, OBJ_NAME_LEN - 1, EXPR_MAX_SRC,
           BOARD_UI_COUNT, BOARD_AO_COUNT, BOARD_DO_COUNT);
    for (int i = 0; i < obj_type_count(); i++) {
        const obj_type_t *t = obj_type(i);
        printf("%s{\"name\":\"%s\",\"cat\":\"%s\",\"slots\":[", i ? "," : "", t->name, CAT[t->category]);
        for (int k = 0; k < t->slot_count; k++)
            printf("%s{\"name\":\"%s\",\"dir\":\"%s\",\"type\":\"%s\",\"def\":%g}", k ? "," : "",
                   t->slots[k].name, DIR[t->slots[k].dir], t->slots[k].type == VT_BOOL ? "bool" : "float", t->slots[k].def);
        printf("]}");
    }
    printf("]}\n");
}

static int fail(const char *msg) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "ok", 0);
    cJSON_AddStringToObject(o, "error", msg);
    char *s = cJSON_PrintUnformatted(o);
    puts(s ? s : "{\"ok\":false}");
    return 0;
}
static double num(const cJSON *o, const char *k, double d) {
    const cJSON *v = cJSON_GetObjectItem(o, k);
    return cJSON_IsNumber(v) ? v->valuedouble : d;
}
static double as_num(const cJSON *v) { return cJSON_IsBool(v) ? cJSON_IsTrue(v) : v ? v->valuedouble : 0; }

static const char *apply_event(const cJSON *e) {
    static char err[160];
    const cJSON *a;
    if ((a = cJSON_GetObjectItem(e, "ui"))) {
        int ch = (int)as_num(cJSON_GetArrayItem(a, 0));
        const cJSON *v = cJSON_GetArrayItem(a, 1);
        if (ch < 1 || ch > BOARD_UI_COUNT) return "event: bad UI channel";
        s_ui_fault[ch] = cJSON_IsNull(v);
        if (!s_ui_fault[ch]) s_ui[ch] = (float)as_num(v);
    }
    if ((a = cJSON_GetObjectItem(e, "contact"))) {
        int ch = (int)as_num(cJSON_GetArrayItem(a, 0));
        if (ch < 1 || ch > BOARD_UI_COUNT) return "event: bad UI channel";
        s_contact[ch] = as_num(cJSON_GetArrayItem(a, 1)) != 0;
    }
    if ((a = cJSON_GetObjectItem(e, "bac"))) {
        const char *k = cJSON_GetStringValue(cJSON_GetArrayItem(a, 0));
        const cJSON *v = cJSON_GetArrayItem(a, 2);
        int pt = !k ? -1 : !strcmp(k, "AV") ? BAC_PT_AV : !strcmp(k, "BV") ? BAC_PT_BV :
                 !strcmp(k, "BO") ? BAC_PT_BO : !strcmp(k, "AO") ? BAC_PT_AO : -1;
        if (pt < 0) return "event: bad BACnet point";
        bacnet_cmd((bac_pt_t)pt, (int)as_num(cJSON_GetArrayItem(a, 1)), 8, (float)as_num(v), cJSON_IsNull(v));
    }
    if ((a = cJSON_GetObjectItem(e, "slot"))) {
        const char *sl = cJSON_GetStringValue(cJSON_GetArrayItem(a, 1));
        if (!sl || engine_set_slot((uint16_t)as_num(cJSON_GetArrayItem(a, 0)), sl,
                                   as_num(cJSON_GetArrayItem(a, 2)), err, sizeof err) != ESP_OK)
            return sl ? err : "event: bad slot";
    }
    return NULL;
}

static int run(void) {
    size_t cap = 1 << 16, n = 0, got;
    char *buf = malloc(cap);
    while (buf && (got = fread(buf + n, 1, cap - n - 1, stdin)) > 0) {
        n += got;
        if (cap - n < 2) { char *nb = realloc(buf, cap *= 2); if (!nb) return 1; buf = nb; }
    }
    if (!buf) return 1;
    buf[n] = 0;
    cJSON *rq = cJSON_Parse(buf);
    cJSON *prog = rq ? cJSON_GetObjectItem(rq, "program") : NULL;
    if (!prog) return fail("bad request");

    for (int i = 1; i <= BOARD_UI_COUNT; i++) s_ui[i] = 22.0f;    // the caller normally sets every used input
    s_lock = xSemaphoreCreateMutex();
    objects_init();
    char err[256] = "";
    char *pj = cJSON_PrintUnformatted(prog);
    if (!pj || engine_apply_json(pj, strlen(pj), err, sizeof err) != ESP_OK) return fail(err);

    double duration = num(rq, "duration", 0), every = num(rq, "every", 1);
    if (!(duration <= 172800)) return fail("duration is limited to 48 h");
    if (!(every >= 0.01)) return fail("every must be at least 0.01 s");

    cJSON *watch = cJSON_GetObjectItem(rq, "watch");
    int nw = cJSON_GetArraySize(watch);
    struct { uint16_t id; const char *slot; } *w = calloc((size_t)nw + 1, sizeof *w);
    if (!w) return 1;
    for (int i = 0; i < nw; i++) {
        cJSON *e = cJSON_GetArrayItem(watch, i);
        w[i].id = (uint16_t)as_num(cJSON_GetArrayItem(e, 0));
        w[i].slot = cJSON_GetStringValue(cJSON_GetArrayItem(e, 1));
        if (!w[i].slot || !engine_read_slot(w[i].id, -1, w[i].slot, &(float){0}, &(bool){0}, NULL, 0, NULL, 0))
            return fail("watch: no such object or slot");
    }

    char *ex = engine_exec_json();
    printf("{\"ok\":true,\"exec\":%s,\"every\":%g,\"samples\":[", ex ? ex : "null", every);
    const cJSON *ev = cJSON_GetObjectItem(rq, "events");
    ev = ev ? ev->child : NULL;
    double dt = s_prog->scan_ms / 1000.0;
    long rows = 0;
    const char *ee = NULL;
    for (long k = 0; !ee; k++) {
        double t = k * dt;
        while (ev && num(ev, "t", 0) <= t + 1e-9 && !ee) { ee = apply_event(ev); ev = ev->next; }
        if (ee) break;
        run_scan(s_prog, (float)dt);
        if (t + 1e-9 >= rows * every) {
            printf(rows ? ",[" : "[");
            for (int i = 0; i < nw; i++) {
                float v = 0; bool b;
                engine_read_slot(w[i].id, -1, w[i].slot, &v, &b, NULL, 0, NULL, 0);
                printf(i ? ",%g" : "%g", v);
            }
            printf("]");
            rows++;
        }
        if (t >= duration - 1e-9) break;
    }
    printf("]");
    if (ee) { cJSON *s = cJSON_CreateString(ee); printf(",\"eventError\":%s", cJSON_PrintUnformatted(s)); }
    printf("}\n");
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "meta")) { print_meta(); return 0; }
    if (argc == 2 && !strcmp(argv[1], "run"))  return run();
    fprintf(stderr, "usage: engine_sim meta | engine_sim run < request.json\n");
    return 2;
}
