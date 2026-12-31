// engine_sim.c - the firmware's own engine.c / objects.c / expr.c as a WebAssembly module.
// The board points, BACnet store, clock and flash are the only parts replaced here.
//
// One export, sim_call(json) -> json. The agent in the wiresheet page uses it to check
// and simulate a draft; the development server uses it as a stand-in controller.
//   {"cmd":"meta"}   the object catalogue
//   {"cmd":"run", "program":{..}, "duration":s, "every":s, "events":[..], "watch":[[id,"slot"],..]}
//       events, sorted by t: {"t":s, "ui":[ch,value|null], "contact":[ch,bool], "pin":[gpio,bool],
//         "bac":["AV"|"BV"|"AO"|"BO"|"MSV",inst,value|null], "silent":["MSV"|"BV",inst], "slot":[id,"name",value],
//         "remote":[id,value|null], "update":{program}}
//       ui null = sensor fault. remote = what another controller sends to a Remote...Input, null = lost. bac = a BMS write at priority 8, null = release; the
//       BMS then keeps repeating it until "silent" (the connection is lost).
//       -> {"ok":true,"exec":{..},"every":s,"samples":[[v,..],..]} or {"ok":false,"error":".."}
//   Stand-in controller: {"cmd":"init"}, "step" (seconds), "event", "apply", "update" (rev),
//       "edit" (body), "expr", "program", "live", "exec", "io", "script" (body), "scripts", "scriptlive" (id)
//   {"cmd":"check","src":".."}   compiles a script: its slots and variables, or the mistake
#include "engine.c"
#include "board_io.h"
#include <stdarg.h>
void hwsim_set_pin(int pin, int level);   // hwsim.c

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
static float s_ao[BOARD_AO_COUNT + 1];
static bool  s_do[BOARD_DO_COUNT + 1];
void board_ao_write(int ch, float pct) { s_ao[ch] = pct; }
void board_do_write(int ch, bool on)   { s_do[ch] = on; }

// ---- simulated BACnet store: 16-level priority array, as in the firmware ----
typedef struct { float val[17]; bool set[17]; float def; } sim_pt_t;
static sim_pt_t s_pt[5][16];
static uint32_t s_writes[5][16];
static bool     s_alive[5][16];                 // the BMS repeats its last write
static struct { float v; bool on; } s_remote[65536];                 // by object id: ids are 16 bits
void net_remote_read(uint16_t id, float *v, bool *online) { *v = s_remote[id].v; *online = s_remote[id].on; }
static bool pt_ok(int pt, int i) { return pt >= 0 && pt < 5 && i >= 0 && i < 16; }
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
uint32_t bacnet_client_writes(bac_pt_t pt, int i) { return !pt_ok(pt, i) ? 0 : s_alive[pt][i] ? ++s_writes[pt][i] : s_writes[pt][i]; }
void bacnet_bridge_apply_from_program(program_t *p) { (void)p; }
bool bacnet_bridge_running(void) { return true; }

// --------------------------------------------------------------------------
static sbuf_t s_out;
static void put(const char *f, ...) {
    char b[256];
    va_list a; va_start(a, f); vsnprintf(b, sizeof b, f, a); va_end(a);
    sb_cstr(&s_out, b);
}
static void fail(const char *msg) {
    s_out.len = 0;
    put("{\"ok\":false,\"error\":"); sb_qstr(&s_out, msg); put("}");
}
static void raw_json(char *j) { sb_cstr(&s_out, j ? j : "null"); free(j); }

static void meta(void) {
    static const char *CAT[] = { "input", "control", "output" }, *DIR[] = { "config", "in", "out" };
    put("{\"version\":\"%s\",\"chip\":\"sim\",\"maxObjs\":%d,\"maxLinks\":%d,\"maxName\":%d,\"maxExpr\":%d,",
        ESP_ENGINE_VERSION, MAX_OBJS, MAX_LINKS, OBJ_NAME_LEN - 1, EXPR_MAX_SRC);
    put("\"board\":{\"ui\":%d,\"ao\":%d,\"do\":%d},\"adcPins\":[],\"dioPins\":[],\"types\":[", BOARD_UI_COUNT, BOARD_AO_COUNT, BOARD_DO_COUNT);
    for (int i = 0; i < obj_type_count(); i++) {
        const obj_type_t *t = obj_type(i);
        put("%s{\"name\":\"%s\",\"category\":\"%s\",\"slots\":[", i ? "," : "", t->name, CAT[t->category]);
        for (int k = 0; k < t->slot_count; k++)
            put("%s{\"name\":\"%s\",\"dir\":\"%s\",\"type\":\"%s\",\"def\":%g}", k ? "," : "",
                t->slots[k].name, DIR[t->slots[k].dir], t->slots[k].type == VT_BOOL ? "bool" : "float", t->slots[k].def);
        put("]}");
    }
    put("]}");
}

static double num(const cJSON *o, const char *k, double d) {
    const cJSON *v = cJSON_GetObjectItem(o, k);
    return cJSON_IsNumber(v) ? v->valuedouble : d;
}
static long long clip(double v) { return v > -2e9 && v < 2e9 ? (long long)v : -1; }
static double as_num(const cJSON *v) { return cJSON_IsBool(v) ? cJSON_IsTrue(v) : v ? v->valuedouble : 0; }

static int point(const char *k) {
    static const char *const N[] = { "AV", "BV", "BO", "AO", "MSV" };     // as bac_pt_t
    for (int i = 0; k && i < 5; i++) if (!strcmp(k, N[i])) return i;
    return -1;
}
static const char *apply_event(const cJSON *e) {
    static char err[160];
    const cJSON *a;
    if ((a = cJSON_GetObjectItem(e, "ui"))) {
        int ch = (int)clip(as_num(cJSON_GetArrayItem(a, 0)));
        const cJSON *v = cJSON_GetArrayItem(a, 1);
        if (ch < 1 || ch > BOARD_UI_COUNT) return "event: bad UI channel";
        s_ui_fault[ch] = cJSON_IsNull(v);
        if (!s_ui_fault[ch]) s_ui[ch] = (float)as_num(v);
    }
    if ((a = cJSON_GetObjectItem(e, "contact"))) {
        int ch = (int)clip(as_num(cJSON_GetArrayItem(a, 0)));
        if (ch < 1 || ch > BOARD_UI_COUNT) return "event: bad UI channel";
        s_contact[ch] = as_num(cJSON_GetArrayItem(a, 1)) != 0;
    }
    if ((a = cJSON_GetObjectItem(e, "pin"))) hwsim_set_pin((int)clip(as_num(cJSON_GetArrayItem(a, 0))), as_num(cJSON_GetArrayItem(a, 1)) != 0);
    if ((a = cJSON_GetObjectItem(e, "bac"))) {
        const char *k = cJSON_GetStringValue(cJSON_GetArrayItem(a, 0));
        const cJSON *v = cJSON_GetArrayItem(a, 2);
        int pt = point(k), i = (int)clip(as_num(cJSON_GetArrayItem(a, 1)));
        if (!pt_ok(pt, i)) return "event: bad BACnet point";
        bacnet_cmd((bac_pt_t)pt, i, 8, (float)as_num(v), cJSON_IsNull(v));
        s_alive[pt][i] = true; s_writes[pt][i]++;
    }
    if ((a = cJSON_GetObjectItem(e, "silent"))) {
        int pt = point(cJSON_GetStringValue(cJSON_GetArrayItem(a, 0))), i = (int)clip(as_num(cJSON_GetArrayItem(a, 1)));
        if (!pt_ok(pt, i)) return "event: bad BACnet point";
        s_alive[pt][i] = false;
    }
    if ((a = cJSON_GetObjectItem(e, "remote"))) {
        uint16_t id = (uint16_t)clip(as_num(cJSON_GetArrayItem(a, 0)));
        const cJSON *v = cJSON_GetArrayItem(a, 1);
        s_remote[id].on = !cJSON_IsNull(v);                          // a lost link keeps its last value, as on the controller
        if (s_remote[id].on) s_remote[id].v = (float)as_num(v);
    }
    if ((a = cJSON_GetObjectItem(e, "slot"))) {
        const char *sl = cJSON_GetStringValue(cJSON_GetArrayItem(a, 1));
        if (!sl || engine_set_slot((uint16_t)clip(as_num(cJSON_GetArrayItem(a, 0))), sl,
                                   as_num(cJSON_GetArrayItem(a, 2)), err, sizeof err) != ESP_OK)
            return sl ? err : "event: bad slot";
    }
    if ((a = cJSON_GetObjectItem(e, "update"))) {       // a live change, as POST /api/program?keep=1
        char *j = cJSON_PrintUnformatted(a);
        esp_err_t r = engine_update_json(j, strlen(j), -1, err, sizeof err);
        free(j);
        if (r != ESP_OK) return err;
    }
    return NULL;
}

static void init(void) {
    static bool done;
    if (done) return;
    done = true;
    for (int i = 1; i <= BOARD_UI_COUNT; i++) s_ui[i] = 22.0f;    // the caller normally sets every used input
    s_lock = xSemaphoreCreateMutex();
    objects_init();
    s_prog = calloc(1, sizeof(program_t));
    if (s_prog) s_prog->scan_ms = 50;
}

static void run(const cJSON *rq) {
    char err[256] = "";
    init();
    char *pj = cJSON_PrintUnformatted(cJSON_GetObjectItem(rq, "program"));
    if (!pj) { fail("bad request"); return; }
    esp_err_t r = engine_apply_json(pj, strlen(pj), err, sizeof err);
    free(pj);
    if (r != ESP_OK) { fail(err); return; }

    double duration = num(rq, "duration", 0), every = num(rq, "every", 1);
    if (!(duration <= 172800)) { fail("duration is limited to 48 h"); return; }
    if (!(every >= 0.01)) { fail("every must be at least 0.01 s"); return; }

    const cJSON *watch = cJSON_GetObjectItem(rq, "watch");
    int nw = cJSON_GetArraySize(watch), n = 0;
    struct { uint16_t id; int slot; } *w = calloc((size_t)nw + 1, sizeof *w);
    if (!w) { fail("out of memory"); return; }
    const cJSON *e;
    cJSON_ArrayForEach(e, watch) {
        w[n].id = (uint16_t)clip(as_num(cJSON_GetArrayItem(e, 0)));
        const obj_inst_t *o = find_obj(s_prog, w[n].id);
        const char *sl = cJSON_GetStringValue(cJSON_GetArrayItem(e, 1));
        w[n].slot = o && sl ? slot_index(obj_type_of(o), sl) : -1;
        if (w[n++].slot < 0) { free(w); fail("watch: no such object or slot"); return; }
    }

    put("{\"ok\":true,\"exec\":"); raw_json(engine_exec_json());
    put(",\"every\":%g,\"samples\":[", every);
    const cJSON *ev = cJSON_GetObjectItem(rq, "events");
    ev = ev ? ev->child : NULL;
    double dt = s_prog->scan_ms / 1000.0;
    long rows = 0;
    const char *ee = NULL;
    for (long k = 0; ; k++) {
        double t = k * dt;
        while (ev && num(ev, "t", 0) <= t + 1e-9 && !ee) { ee = apply_event(ev); ev = ev->next; }
        if (ee) break;
        run_scan(s_prog, (float)dt);
        if (t + 1e-9 >= rows * every) {
            put(rows ? ",[" : "[");
            for (int i = 0; i < nw; i++) {
                float v = 0; bool b;
                engine_read_slot(w[i].id, w[i].slot, NULL, &v, &b, NULL, 0, NULL, 0);
                put(i ? ",%g" : "%g", v);
            }
            put("]");
            rows++;
        }
        if (t >= duration - 1e-9) break;
    }
    put("]");
    put(",\"faults\":["); n = 0;
    for (int i = 0; i < s_prog->obj_count; i++) {
        const obj_inst_t *o = &s_prog->objs[i];
        int line; const char *f = o->script && o->hw ? script_fault(o->hw, &line) : "";
        if (f[0]) { put("%s{\"id\":%u,\"line\":%d,\"error\":", n++ ? "," : "", (unsigned)o->id, line); sb_qstr(&s_out, f); put("}"); }
    }
    put("]");
    if (ee) { put(",\"eventError\":"); sb_qstr(&s_out, ee); }
    put("}");
    free(w);
}

static void reply(esp_err_t e, const char *err) {
    if (e == ESP_OK) put("{\"ok\":true,\"rev\":%u}", (unsigned)engine_rev());
    else { fail(err[0] ? err : "failed"); s_out.len--; put(",\"conflict\":%s}", e == ESP_ERR_INVALID_STATE ? "true" : "false"); }
}
static void edit(cJSON *j) {                          // the operations of POST /api/edit
    char err[160] = "";
    esp_err_t e = ESP_FAIL;
    const char *op = cJSON_GetStringValue(cJSON_GetObjectItem(j, "op"));
    uint16_t id = (uint16_t)clip(num(j, "id", 0));
    cJSON *lk = cJSON_GetObjectItem(j, "link");
    if (!op) snprintf(err, sizeof err, "missing op");
    else if (!strcmp(op, "addObj"))  e = engine_add_object(cJSON_GetObjectItem(j, "obj"), err, sizeof err);
    else if (!strcmp(op, "delObj"))  e = engine_del_object(id, err, sizeof err);
    else if (!strcmp(op, "addLink")) e = engine_add_link(lk, err, sizeof err);
    else if (!strcmp(op, "delLink")) e = engine_del_link((uint16_t)clip(num(lk, "dst", 0)), cJSON_GetStringValue(cJSON_GetObjectItem(lk, "dstSlot")), err, sizeof err);
    else if (!strcmp(op, "move"))    e = engine_move_object(id, (int)clip(num(j, "x", 0)), (int)clip(num(j, "y", 0)), err, sizeof err);
    else if (!strcmp(op, "rename"))  e = engine_rename_object(id, cJSON_GetStringValue(cJSON_GetObjectItem(j, "name")), err, sizeof err);
    else if (!strcmp(op, "scan"))    e = engine_set_scan_ms((uint32_t)clip(num(j, "ms", 50)));
    reply(e, err);
}

static void call(cJSON *rq) {
    const char *cmd = cJSON_GetStringValue(cJSON_GetObjectItem(rq, "cmd"));
    char err[256] = "";
    if (!cmd) { fail("bad request"); return; }
    if (!strcmp(cmd, "meta")) { meta(); return; }
    if (!strcmp(cmd, "run"))  { run(rq); return; }
    if (!strcmp(cmd, "check")) { const char *src = cJSON_GetStringValue(cJSON_GetObjectItem(rq, "src")); raw_json(engine_script_check_json(src ? src : "")); return; }
    init();
    if (!strcmp(cmd, "init")) reply(ESP_OK, "");
    else if (!strcmp(cmd, "step")) {
        double dt = s_prog->scan_ms / 1000.0;
        for (double t = 0; t < num(rq, "seconds", 0) - 1e-9; t += dt) run_scan(s_prog, (float)dt);
        reply(ESP_OK, "");
    }
    else if (!strcmp(cmd, "event")) { const char *e = apply_event(rq); if (e) fail(e); else reply(ESP_OK, ""); }
    else if (!strcmp(cmd, "apply") || !strcmp(cmd, "update")) {
        char *j = cJSON_PrintUnformatted(cJSON_GetObjectItem(rq, "program"));
        if (!j) { fail("bad request"); return; }
        reply(cmd[0] == 'a' ? engine_apply_json(j, strlen(j), err, sizeof err)
                            : engine_update_json(j, strlen(j), (long long)clip(num(rq, "rev", -1)), err, sizeof err), err);
        free(j);
    }
    else if (!strcmp(cmd, "edit"))    edit(cJSON_GetObjectItem(rq, "body"));
    else if (!strcmp(cmd, "expr"))    reply(engine_set_expr((uint16_t)clip(num(rq, "id", 0)), cJSON_GetStringValue(cJSON_GetObjectItem(rq, "expr")), err, sizeof err), err);
    else if (!strcmp(cmd, "program")) raw_json(engine_program_json());
    else if (!strcmp(cmd, "live"))    raw_json(engine_live_json());
    else if (!strcmp(cmd, "scripts")) raw_json(engine_scripts_json());
    else if (!strcmp(cmd, "scriptlive")) raw_json(engine_script_live_json((uint16_t)clip(num(rq, "id", 0))));
    else if (!strcmp(cmd, "script")) {                // POST /api/script
        const cJSON *b = cJSON_GetObjectItem(rq, "body");
        const char *name = cJSON_GetStringValue(cJSON_GetObjectItem(b, "name"));
        int dropped, line = 0, col = 0;
        if (cJSON_IsTrue(cJSON_GetObjectItem(b, "delete"))) { reply(engine_del_script(name, err, sizeof err), err); return; }
        if (engine_set_script(name, cJSON_GetStringValue(cJSON_GetObjectItem(b, "rename")), cJSON_GetStringValue(cJSON_GetObjectItem(b, "src")), &dropped, &line, &col, err, sizeof err) == ESP_OK)
            put("{\"ok\":true,\"dropped\":%d}", dropped);
        else { fail(err); s_out.len--; put(",\"line\":%d,\"col\":%d}", line, col); }
    }
    else if (!strcmp(cmd, "exec"))    raw_json(engine_exec_json());
    else if (!strcmp(cmd, "io")) {
        put("{\"ao\":[");
        for (int i = 1; i <= BOARD_AO_COUNT; i++) put(i > 1 ? ",%g" : "%g", s_ao[i]);
        put("],\"do\":[");
        for (int i = 1; i <= BOARD_DO_COUNT; i++) put(i > 1 ? ",%d" : "%d", s_do[i]);
        put("]}");
    }
    else fail("unknown command");
}

__attribute__((export_name("sim_alloc"))) void *sim_alloc(size_t n) { return malloc(n); }
// The reply stays valid until the next call. The request buffer is freed here.
__attribute__((export_name("sim_call"))) const char *sim_call(char *json) {
    free(s_out.b);
    sb_init(&s_out, 4096);
    cJSON *rq = cJSON_Parse(json);
    free(json);
    if (rq) call(rq); else fail("bad request");
    cJSON_Delete(rq);
    return s_out.ok ? s_out.b : "{\"ok\":false,\"error\":\"out of memory\"}";
}
