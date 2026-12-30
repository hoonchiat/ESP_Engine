// web_api.c - control-engine REST API handlers.
#include "web_api.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>   // strncasecmp (Origin/Host compare)

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_system.h"        // esp_get_free_heap_size() for the meta-cache build log
#include "esp_timer.h"         // esp_timer_get_time() for the write rate-limit
#include "lwip/sockets.h"      // close() for the WS socket-close hook
#include "cJSON.h"

#ifdef ESP_ENGINE_BOARD_IO
#include <math.h>
#include "board_io.h"
#endif
#include "engine.h"
#include "objects.h"
#include "bacnet_bridge.h"
#include "dash_store.h"
#include "net_remote.h"  // peer discovery + manual-IP store (network data sharing)
#include "app_cores.h"   // CORE_NET task affinity (no-op on single-core)
#ifdef ESP_ENGINE_AI_RELAY
#include "ai_relay_win.h"  // Windows only: sends AI requests to OpenCode
#endif
#include "auth_store.h"  // shared bearer / cluster token (v1.7)

static const char *TAG = "web_api";
#define MAX_BODY 65536   // a full 128-obj / 300-link program JSON is ~45 KB

// --- who may do what -------------------------------------------------------
// Defence-in-depth headers set on every reply.
static void sec_headers(httpd_req_t *req) {
    httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
}

static esp_err_t fail(httpd_req_t *req, const char *status, const char *error) {
    cJSON *r = cJSON_CreateObject();
    cJSON_AddBoolToObject(r, "ok", false);
    cJSON_AddStringToObject(r, "error", error);
    char *s = cJSON_PrintUnformatted(r);
    cJSON_Delete(r);
    httpd_resp_set_status(req, status);
    esp_err_t e = httpd_resp_sendstr(req, s ? s : "{\"ok\":false}");
    free(s);
    return e;
}
static esp_err_t answer(httpd_req_t *req, esp_err_t e, const char *err) {
    return e == ESP_OK ? httpd_resp_sendstr(req, "{\"ok\":true}") : fail(req, "400 Bad Request", err[0] ? err : "failed");
}

// The host in "host:port" or "http://host:port": returns its length, *h its start.
static size_t host_part(const char *s, const char **h) {
    const char *p = strstr(s, "://");
    *h = p = p ? p + 3 : s;
    return *p == '[' ? strcspn(p, "]") + 1 : strcspn(p, ":/");
}
// An IP address, a name without a dot, or an ending that public DNS never answers for.
static bool local_name(const char *h, size_t n) {
    static const char *end[] = { ".local", ".lan", ".home", ".internal", ".home.arpa", ".localhost" };
    if (n == 0) return false;
    if (h[0] == '[' || strspn(h, "0123456789.") >= n || !memchr(h, '.', n)) return true;
    for (size_t i = 0; i < sizeof end / sizeof end[0]; i++) {
        size_t k = strlen(end[i]);
        if (n > k && strncasecmp(h + n - k, end[i], k) == 0) return true;
    }
    return false;
}

// Classify a request by its Origin header against its Host:
//   0 = no Origin  -> non-browser client (a peer unit's esp_http_client / WS sends
//                     none) or a top-level navigation -> allow.
//   1 = Origin host == Host host -> same-origin browser request -> allow.
//  -1 = Origin host != Host       -> cross-site browser request -> block.
// Only hostnames are compared (any :port is ignored); the device serves on :80.
static int origin_state(httpd_req_t *req, bool *local) {
    if (httpd_req_get_hdr_value_len(req, "Origin") == 0) return 0;
    char origin[128], host[80];
    if (httpd_req_get_hdr_value_str(req, "Origin", origin, sizeof origin) != ESP_OK) return -1;
    if (httpd_req_get_hdr_value_str(req, "Host",   host,   sizeof host)   != ESP_OK) return -1;
    const char *o, *h;
    size_t ol = host_part(origin, &o), hl = host_part(host, &h);
    if (local) *local = local_name(h, hl);
    return (ol == hl && strncasecmp(o, h, hl) == 0) ? 1 : -1;
}

// Cross-origin read access, only on the GETs that a peer unit's page reads at design time
// (/api/meta, /api/program, /api/slotval), and only for a page that is itself on the local
// network: a web site must not read the sheet through a visitor's browser.
static void cors(httpd_req_t *req) {
    static char origin[128];               // kept until the reply is sent; one httpd task
    if (httpd_req_get_hdr_value_str(req, "Origin", origin, sizeof origin) != ESP_OK || !strstr(origin, "://")) return;
    const char *h; unsigned a, b, c, d;
    size_t n = host_part(origin, &h);
    if (h[0] == '[' || !local_name(h, n)) return;
    if (sscanf(h, "%u.%u.%u.%u", &a, &b, &c, &d) == 4) {        // an address: private ranges only
        static const struct { uint32_t net, mask; } lan[] = {
            { 0x0A000000, 0xFF000000 }, { 0xAC100000, 0xFFF00000 }, { 0xC0A80000, 0xFFFF0000 },
            { 0xA9FE0000, 0xFFFF0000 }, { 0x64400000, 0xFFC00000 }, { 0x7F000000, 0xFF000000 } };
        uint32_t ip = a << 24 | (b & 255) << 16 | (c & 255) << 8 | (d & 255);
        bool ok = false;
        for (size_t i = 0; i < sizeof lan / sizeof lan[0]; i++) ok |= a < 256 && (ip & lan[i].mask) == lan[i].net;
        if (!ok) return;
    }
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", origin);
    httpd_resp_set_hdr(req, "Vary", "Origin");
}

// CSRF guard for state-changing (POST) endpoints: reject a cross-site browser
// request. The UI only ever POSTs same-origin, and device-to-device writes carry
// no Origin, so both pass; a drive-by page on another origin is rejected. A web site can
// also point its own name at this unit (DNS rebinding) and so look same-origin: without a
// token, a browser may therefore write only through a local name or an IP address.
static bool csrf_blocked(httpd_req_t *req) {
    bool local = true;
    int o = origin_state(req, &local);
    if (o == 0 || (o == 1 && (local || auth_enabled()))) return false;
    fail(req, "403 Forbidden", o == 1 ? "open this unit by its IP address or its .local name, or set a device token"
                                      : "cross-site request blocked");
    return true;
}

// --- v1.7 auth -------------------------------------------------------------
// Bearer-token gate for state-changing endpoints. OPEN until a token is
// provisioned (auth_enabled() == false); once set, a write must carry
// "Authorization: Bearer <token>" (the shared cluster key). Peer units send the
// same header on device-to-device writes. Returns true (and sends 401) if blocked.
// Guessing is slow: after 10 wrong tokens an address waits half a minute.
#define WRONG_MAX     10
#define WRONG_WAIT_US 30000000LL
static uint32_t client_ip(httpd_req_t *req) {
    struct sockaddr_storage a; socklen_t n = sizeof a;
    memset(&a, 0, sizeof a);
    if (getpeername(httpd_req_to_sockfd(req), (struct sockaddr *)&a, &n) != 0) return 0;
    uint32_t ip;
    memcpy(&ip, a.ss_family == AF_INET ? (const uint8_t *)&((struct sockaddr_in *)&a)->sin_addr
                                       : (const uint8_t *)&((struct sockaddr_in6 *)&a)->sin6_addr + 12, 4);
    return ip;
}
static bool auth_blocked(httpd_req_t *req) {
    static struct { uint32_t ip; int n; int64_t last; } wrong[8];   // only the httpd task is here
    if (!auth_enabled()) return false;
    char hdr[AUTH_TOKEN_MAXLEN + 16];
    const char *tok = NULL;
    if (httpd_req_get_hdr_value_str(req, "Authorization", hdr, sizeof hdr) == ESP_OK &&
        strncasecmp(hdr, "Bearer ", 7) == 0)
        tok = hdr + 7;
    if (tok) {
        uint32_t ip = client_ip(req);
        int64_t now = esp_timer_get_time();
        int k = 0;
        for (int i = 0; i < 8; i++) {
            if (wrong[i].n && wrong[i].ip == ip) { k = i; break; }
            if (wrong[i].last < wrong[k].last) k = i;               // else the oldest entry
        }
        if (wrong[k].ip != ip || now - wrong[k].last > WRONG_WAIT_US) wrong[k].n = 0;
        if (wrong[k].n >= WRONG_MAX) {
            fail(req, "429 Too Many Requests", "too many wrong tokens: wait half a minute");
            return true;
        }
        if (auth_match(tok)) { wrong[k].n = 0; return false; }
        wrong[k].ip = ip; wrong[k].last = now; wrong[k].n++;
    }
    fail(req, "401 Unauthorized", "auth required");
    return true;
}

// --- v1.7 write rate-limit -------------------------------------------------
// Global token bucket across all write endpoints. Generous enough that normal UI
// bursts never hit it, but a tight abuse loop (flash wear / httpd-task DoS) is
// capped. Returns true (and sends 429) when over budget.
#define RL_BURST  120.0f
#define RL_RATE    60.0f   // tokens refilled per second
static portMUX_TYPE s_rl_mux = portMUX_INITIALIZER_UNLOCKED;
static float   s_rl_tokens  = RL_BURST;
static int64_t s_rl_last_us = 0;
static bool rate_limited(httpd_req_t *req) {
    int64_t now = esp_timer_get_time();
    bool limited = false;
    portENTER_CRITICAL(&s_rl_mux);
    if (s_rl_last_us == 0) s_rl_last_us = now;
    s_rl_tokens += ((float)(now - s_rl_last_us) / 1e6f) * RL_RATE;
    s_rl_last_us = now;
    if (s_rl_tokens > RL_BURST) s_rl_tokens = RL_BURST;
    if (s_rl_tokens >= 1.0f) s_rl_tokens -= 1.0f;
    else limited = true;
    portEXIT_CRITICAL(&s_rl_mux);
    if (limited) fail(req, "429 Too Many Requests", "rate limited");
    return limited;
}

// --- every state-changing request comes through here ------------------------
// Checks the request, reads its body whole and hands it over. A sender gets a limited time
// in total, so that one that trickles bytes cannot hold up the only httpd task.
#define BODY_TIME_US 10000000LL
typedef struct { esp_err_t (*fn)(httpd_req_t *req, char *body, int len); size_t max; } post_t;

static bool take(httpd_req_t *req, char *buf, size_t want, int64_t until) {
    for (size_t got = 0; got < want; ) {
        int r = httpd_req_recv(req, buf + got, want - got);
        if (r <= 0 || esp_timer_get_time() > until) return false;
        got += (size_t)r;
    }
    return true;
}
static esp_err_t post(httpd_req_t *req) {
    const post_t *p = req->user_ctx;
    size_t len = req->content_len;
    int64_t until = esp_timer_get_time() + BODY_TIME_US;
    httpd_resp_set_type(req, "application/json");
    sec_headers(req);
    if (!csrf_blocked(req) && !rate_limited(req) && !auth_blocked(req)) {
        char *body = len <= p->max ? malloc(len + 1) : NULL;
        if (body) {
            esp_err_t e = ESP_FAIL;                      // not OK makes httpd close the connection
            if (take(req, body, len, until)) { body[len] = '\0'; e = p->fn(req, body, (int)len); }
            else fail(req, "400 Bad Request", "receive failed");
            free(body);
            return e;
        }
        if (len > p->max) fail(req, "413 Content Too Large", "request too large");
        else              fail(req, "500 Internal Server Error", "out of memory");
    }
    char skip[128];                                      // refused: let the sender finish, so that it reads why
    if (len > MAX_BODY) return ESP_FAIL;
    for (until -= BODY_TIME_US * 8 / 10; len; ) {
        size_t n = len < sizeof skip ? len : sizeof skip;
        if (!take(req, skip, n, until)) return ESP_FAIL;
        len -= n;
    }
    return ESP_OK;
}

// GET /api/meta -> object-type catalog + valid pin lists.
// The catalog (types, slots, pin lists, limits, version) is fixed after boot, yet
// building + printing it is ~8 KB of cJSON work per request. Under heap pressure
// (e.g. the S3 running the net/WS tasks) cJSON_PrintUnformatted() could return NULL
// and the handler would answer a bare "{}", blanking the whole UI. Build it ONCE and
// serve the cached string on every request -- no per-request allocation, no flakiness.
static char *s_meta_cache = NULL;   // built lazily on first request; lives for the program
static char *build_meta_json(void) {
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "chip", CONFIG_IDF_TARGET);   // "esp32s3"
    cJSON_AddStringToObject(root, "version", ESP_ENGINE_VERSION);
    cJSON *types = cJSON_AddArrayToObject(root, "types");
    for (int i = 0; i < obj_type_count(); i++) {
        const obj_type_t *t = obj_type(i);
        cJSON *jt = cJSON_CreateObject();
        cJSON_AddStringToObject(jt, "name", t->name);
        cJSON_AddStringToObject(jt, "category",
            t->category == CAT_INPUT ? "input" : t->category == CAT_OUTPUT ? "output" : "control");
        cJSON *sa = cJSON_AddArrayToObject(jt, "slots");
        for (int s = 0; s < t->slot_count; s++) {
            cJSON *js = cJSON_CreateObject();
            cJSON_AddStringToObject(js, "name", t->slots[s].name);
            cJSON_AddStringToObject(js, "dir",
                t->slots[s].dir == DIR_CONFIG ? "config" : t->slots[s].dir == DIR_IN ? "in" : "out");
            cJSON_AddStringToObject(js, "type", t->slots[s].type == VT_BOOL ? "bool" : "float");
            cJSON_AddNumberToObject(js, "def", t->slots[s].def);
            cJSON_AddItemToArray(sa, js);
        }
        cJSON_AddItemToArray(types, jt);
    }
    int na, nd;
    const int *ap = valid_adc_pins(&na);
    const int *dp = valid_dio_pins(&nd);
    cJSON *aj = cJSON_AddArrayToObject(root, "adcPins");
    for (int i = 0; i < na; i++) cJSON_AddItemToArray(aj, cJSON_CreateNumber(ap[i]));
    cJSON *dj = cJSON_AddArrayToObject(root, "dioPins");
    for (int i = 0; i < nd; i++) cJSON_AddItemToArray(dj, cJSON_CreateNumber(dp[i]));

#ifdef ESP_ENGINE_BOARD_IO
    cJSON_AddBoolToObject(root, "ai", true);      // this build serves the AI panel (/ai.js)
    cJSON_AddBoolToObject(root, "bench", true);   // terminal readings are typed in (/api/board)
#endif

#ifdef ESP_ENGINE_AI_RELAY
    cJSON_AddBoolToObject(root, "relay", true);   // /api/relay sends AI requests for the page
#endif

    // program capacity, so the wiresheet can show counts vs the real limits
    cJSON_AddNumberToObject(root, "maxObjs", MAX_OBJS);
    cJSON_AddNumberToObject(root, "maxLinks", MAX_LINKS);

    char *s = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return s;   // may be NULL if heap was exhausted; caller retries next request
}
static esp_err_t meta_get(httpd_req_t *req) {
    if (!s_meta_cache) s_meta_cache = build_meta_json();   // cache it; NULL -> retried next call
    httpd_resp_set_type(req, "application/json");
    cors(req); sec_headers(req);
    return httpd_resp_sendstr(req, s_meta_cache ? s_meta_cache : "{}");
}

// GET /api/program -> current graph
static esp_err_t program_get(httpd_req_t *req) {
    char *s = engine_program_json();
    httpd_resp_set_type(req, "application/json");
    cors(req); sec_headers(req);
    esp_err_t e = httpd_resp_sendstr(req, s ? s : "{}");
    free(s);
    return e;
}

// GET /api/exec -> execution order (topological) + feedback back-edges (1-scan delays)
static esp_err_t exec_get(httpd_req_t *req) {
    char *s = engine_exec_json();
    httpd_resp_set_type(req, "application/json");
    sec_headers(req);
    esp_err_t e = httpd_resp_sendstr(req, s ? s : "{}");
    free(s);
    return e;
}

// POST /api/program -> validate + apply + persist
static esp_err_t program_post(httpd_req_t *req, char *buf, int total) {
    // ?keep=1[&rev=N]: change the running program in place (engine_update_json)
    char q[48], v[16];
    bool keep = false; long long rev = -1;
    if (httpd_req_get_url_query_str(req, q, sizeof q) == ESP_OK) {
        keep = httpd_query_key_value(q, "keep", v, sizeof v) == ESP_OK && v[0] == '1';
        if (httpd_query_key_value(q, "rev", v, sizeof v) == ESP_OK) rev = strtoll(v, NULL, 10);
    }
    char err[224] = {0};   // room for the reason + object/slot/value detail
    esp_err_t e = keep ? engine_update_json(buf, total, rev, err, sizeof(err))
                       : engine_apply_json(buf, total, err, sizeof(err));

    if (e == ESP_OK) {
        snprintf(q, sizeof q, "{\"ok\":true,\"rev\":%u}", (unsigned)engine_rev());
        return httpd_resp_sendstr(req, q);
    }

    return fail(req, e == ESP_ERR_INVALID_STATE ? "409 Conflict" : "400 Bad Request", err[0] ? err : "apply failed");
}

// GET /api/bacnet -> BACnet server status
static esp_err_t bacnet_get(httpd_req_t *req) {
    char ip[16]; uint16_t port = 0; uint32_t inst = 0; int objs = 0; const char *name = "";
    bacnet_bridge_status(ip, sizeof(ip), &port, &inst, &objs, &name);
    cJSON *r = cJSON_CreateObject();
    cJSON_AddBoolToObject(r, "running", bacnet_bridge_running());
    cJSON_AddStringToObject(r, "ip", ip);
    cJSON_AddNumberToObject(r, "port", port);
    cJSON_AddNumberToObject(r, "instance", inst);
    cJSON_AddStringToObject(r, "name", name ? name : "");
    cJSON_AddNumberToObject(r, "objects", objs);
    char *s = cJSON_PrintUnformatted(r);
    cJSON_Delete(r);
    httpd_resp_set_type(req, "application/json");
    sec_headers(req);
    esp_err_t e = httpd_resp_sendstr(req, s ? s : "{}");
    free(s);
    return e;
}

// GET /api/dashboard -> stored dashboard layout blob (opaque to the firmware)
static esp_err_t dashboard_get(httpd_req_t *req) {
    httpd_resp_set_type(req, "application/json");
    sec_headers(req);
    char *blob = NULL; size_t len = 0;
    if (dash_load(&blob, &len) == ESP_OK && blob) {
        esp_err_t e = httpd_resp_sendstr(req, blob);
        free(blob);
        return e;
    }
    return httpd_resp_sendstr(req, "{\"widgets\":[]}");
}

// POST /api/dashboard -> persist the dashboard layout blob
static esp_err_t dashboard_post(httpd_req_t *req, char *buf, int total) {
    if (total == 0) return fail(req, "400 Bad Request", "empty body");
    return dash_save(buf, total) == ESP_OK ? httpd_resp_sendstr(req, "{\"ok\":true}")
                                           : fail(req, "500 Internal Server Error", "save failed");
}

// POST /api/slot {id, slot, value} -> live-edit one slot (no reprogram)
static esp_err_t slot_post(httpd_req_t *req, char *buf, int total) {
    cJSON *j = cJSON_ParseWithLength(buf, total);
    if (!j) return fail(req, "400 Bad Request", "invalid JSON");
    cJSON *jid = cJSON_GetObjectItem(j, "id");
    const char *slot = cJSON_GetStringValue(cJSON_GetObjectItem(j, "slot"));
    cJSON *jidx = cJSON_GetObjectItem(j, "idx");   // alternative to slot name (RemoteOutput writes)
    cJSON *jv = cJSON_GetObjectItem(j, "value");
    double val = cJSON_IsBool(jv) ? (cJSON_IsTrue(jv) ? 1 : 0) : (cJSON_IsNumber(jv) ? jv->valuedouble : 0);
    char err[128] = {0};
    esp_err_t e;
    if (cJSON_IsNumber(jid) && slot)
        e = engine_set_slot((uint16_t)jid->valueint, slot, val, err, sizeof(err));
    else if (cJSON_IsNumber(jid) && cJSON_IsNumber(jidx))
        e = engine_set_slot_idx((uint16_t)jid->valueint, jidx->valueint, val, err, sizeof(err));
    else { snprintf(err, sizeof(err), "missing id/slot"); e = ESP_FAIL; }
    cJSON_Delete(j);
    return answer(req, e, err);
}

// POST /api/expr {id, expr} -> live-edit a Formula object's expression (no reprogram).
// A bad expression is rejected with the engine's columned reason.
static esp_err_t expr_post(httpd_req_t *req, char *buf, int total) {
    cJSON *j = cJSON_ParseWithLength(buf, total);
    if (!j) return fail(req, "400 Bad Request", "invalid JSON");
    cJSON *jid = cJSON_GetObjectItem(j, "id");
    const char *expr = cJSON_GetStringValue(cJSON_GetObjectItem(j, "expr"));
    char err[128] = {0};
    esp_err_t e;
    if (cJSON_IsNumber(jid)) e = engine_set_expr((uint16_t)jid->valueint, expr ? expr : "", err, sizeof(err));
    else { snprintf(err, sizeof(err), "missing id"); e = ESP_FAIL; }
    cJSON_Delete(j);
    return answer(req, e, err);
}

// GET /api/scripts -> the slots of every script; GET /api/script?id=N -> what one object is doing now
static esp_err_t send_json(httpd_req_t *req, char *s) {
    httpd_resp_set_type(req, "application/json");
    sec_headers(req);
    esp_err_t e = httpd_resp_sendstr(req, s ? s : "{\"ok\":false}");
    free(s);
    return e;
}
static esp_err_t scripts_get(httpd_req_t *req) { return send_json(req, engine_scripts_json()); }
static esp_err_t script_get_live(httpd_req_t *req) {
    char q[32], v[8] = "0";
    if (httpd_req_get_url_query_str(req, q, sizeof q) == ESP_OK) httpd_query_key_value(q, "id", v, sizeof v);
    return send_json(req, engine_script_live_json((uint16_t)atoi(v)));
}
// POST /api/script {name, src[, rename]} or {name, delete:true} -> create, change or remove a script
static esp_err_t script_post(httpd_req_t *req, char *buf, int total) {
    cJSON *j = cJSON_ParseWithLength(buf, total);
    char err[160] = "bad body";
    int dropped = 0, line = 0, col = 0;
    esp_err_t e = ESP_FAIL;
    if (j) {
        const char *name = cJSON_GetStringValue(cJSON_GetObjectItem(j, "name"));
        if (cJSON_IsTrue(cJSON_GetObjectItem(j, "delete"))) e = engine_del_script(name, err, sizeof err);
        else e = engine_set_script(name, cJSON_GetStringValue(cJSON_GetObjectItem(j, "rename")),
                                   cJSON_GetStringValue(cJSON_GetObjectItem(j, "src")), &dropped, &line, &col, err, sizeof err);
        cJSON_Delete(j);
    }
    cJSON *r = cJSON_CreateObject();
    cJSON_AddBoolToObject(r, "ok", e == ESP_OK);
    if (e == ESP_OK) cJSON_AddNumberToObject(r, "dropped", dropped);
    else {
        httpd_resp_set_status(req, "400 Bad Request");
        cJSON_AddStringToObject(r, "error", err);
        cJSON_AddNumberToObject(r, "line", line);
        cJSON_AddNumberToObject(r, "col", col);
    }
    char *s = cJSON_PrintUnformatted(r);
    cJSON_Delete(r);
    esp_err_t re = httpd_resp_sendstr(req, s ? s : "{\"ok\":false}");
    free(s);
    return re;
}

// POST /api/edit {"op":...} -- live incremental wiresheet edits (add/delete an object
// or link, move, rename, scan rate) applied to the RUNNING program between scans, so
// the Program button is no longer needed. Invalid edits are rejected here with the
// engine's clear reason instead of being batched.
static esp_err_t edit_post(httpd_req_t *req, char *buf, int total) {
    cJSON *j = cJSON_ParseWithLength(buf, total);
    if (!j) return fail(req, "400 Bad Request", "invalid JSON");
    const char *op = cJSON_GetStringValue(cJSON_GetObjectItem(j, "op"));
    char err[128] = {0};
    esp_err_t e = ESP_FAIL;
    if (!op) snprintf(err, sizeof err, "missing op");
    else if (!strcmp(op, "addObj")) e = engine_add_object(cJSON_GetObjectItem(j, "obj"), err, sizeof err);
    else if (!strcmp(op, "delObj")) { cJSON *id = cJSON_GetObjectItem(j, "id"); if (cJSON_IsNumber(id)) e = engine_del_object((uint16_t)id->valueint, err, sizeof err); else snprintf(err, sizeof err, "missing id"); }
    else if (!strcmp(op, "addLink")) e = engine_add_link(cJSON_GetObjectItem(j, "link"), err, sizeof err);
    else if (!strcmp(op, "delLink")) {
        cJSON *lk = cJSON_GetObjectItem(j, "link"); if (!lk) lk = j;
        cJSON *d = cJSON_GetObjectItem(lk, "dst"); const char *ds = cJSON_GetStringValue(cJSON_GetObjectItem(lk, "dstSlot"));
        if (cJSON_IsNumber(d) && ds) e = engine_del_link((uint16_t)d->valueint, ds, err, sizeof err); else snprintf(err, sizeof err, "missing dst/dstSlot");
    }
    else if (!strcmp(op, "move")) {
        cJSON *id = cJSON_GetObjectItem(j, "id"), *x = cJSON_GetObjectItem(j, "x"), *y = cJSON_GetObjectItem(j, "y");
        if (cJSON_IsNumber(id) && cJSON_IsNumber(x) && cJSON_IsNumber(y)) e = engine_move_object((uint16_t)id->valueint, x->valueint, y->valueint, err, sizeof err);
        else snprintf(err, sizeof err, "missing id/x/y");
    }
    else if (!strcmp(op, "rename")) {
        cJSON *id = cJSON_GetObjectItem(j, "id"); const char *nm = cJSON_GetStringValue(cJSON_GetObjectItem(j, "name"));
        if (cJSON_IsNumber(id) && nm) e = engine_rename_object((uint16_t)id->valueint, nm, err, sizeof err); else snprintf(err, sizeof err, "missing id/name");
    }
    else if (!strcmp(op, "scan")) {
        cJSON *ms = cJSON_GetObjectItem(j, "ms"); if (cJSON_IsNumber(ms)) e = engine_set_scan_ms((uint32_t)ms->valueint); else snprintf(err, sizeof err, "missing ms");
    }
    else snprintf(err, sizeof err, "unknown op '%s'", op);
    cJSON_Delete(j);
    return answer(req, e, err);
}

// ---- WebSocket live monitor -----------------------------------------------
#define WS_MAX 6
static httpd_handle_t s_srv = NULL;
static int s_ws_fd[WS_MAX];            // 0 == free slot (real socket fds are > 0)
static volatile bool s_ws_busy[WS_MAX]; // a live frame is queued/in-flight for this slot
static int s_ws_busy_ticks[WS_MAX];     // push ticks a slot has stayed busy (lost-cb watchdog)
static uint32_t s_ws_order[WS_MAX];     // handshake sequence per slot (for evict-oldest)
static uint32_t s_ws_seq = 0;           // monotonic handshake counter

static int ws_slot_of(int fd) {
    for (int i = 0; i < WS_MAX; i++) if (s_ws_fd[i] == fd) return i;
    return -1;
}
static void ws_drop_fd(int fd) {
    for (int i = 0; i < WS_MAX; i++) if (s_ws_fd[i] == fd) { s_ws_fd[i] = 0; s_ws_busy[i] = false; s_ws_busy_ticks[i] = 0; }
}

// httpd close hook (httpd_config_t.close_fn): httpd calls this whenever it closes
// ANY socket -- client FIN, recv/send error, LRU purge, or shutdown. We free any
// /ws client slot the socket held so it never lingers, then close the socket
// ourselves (overriding close_fn means we own the close). Without this, a /ws fd
// whose browser navigated away / was purged stayed in the table forever, and once
// the slots filled a second browser could never get a live-stream slot.
void web_api_on_sock_close(httpd_handle_t hd, int sockfd) {
    (void)hd;
    ws_drop_fd(sockfd);
    close(sockfd);
}

// GET /ws -> upgrade; track client fd, drain inbound frames.
static esp_err_t ws_handler(httpd_req_t *req) {
    if (req->method == HTTP_GET) {                 // handshake completed by framework
        if (origin_state(req, NULL) == -1) return ESP_FAIL;  // reject cross-site /ws hijack (peers send no Origin)
        int fd = httpd_req_to_sockfd(req);
        ws_drop_fd(fd);                            // clear any stale slot that reused this fd number
        int slot = -1, evicted = 0;
        for (int i = 0; i < WS_MAX; i++) if (s_ws_fd[i] == 0) { slot = i; break; }
        if (slot < 0) {
            // Table full -- almost always because a slot holds a half-dead fd a
            // client abandoned (a browser closed/navigated/reloaded without a clean
            // WS CLOSE, and the socket lingered writable so neither close_fn nor a
            // send error ever fired). Evict the OLDEST slot so a new browser always
            // gets a live stream; a genuinely live client evicted this way just
            // reconnects via its 4 s watchdog and re-registers. Close the evicted
            // socket too so it stops tying up an httpd socket.
            slot = 0;
            for (int i = 1; i < WS_MAX; i++) if (s_ws_order[i] < s_ws_order[slot]) slot = i;
            evicted = s_ws_fd[slot];
        }
        s_ws_fd[slot] = fd; s_ws_busy[slot] = false; s_ws_busy_ticks[slot] = 0; s_ws_order[slot] = ++s_ws_seq;
        if (evicted > 0) { ESP_LOGW(TAG, "ws table full; evicted fd %d", evicted); httpd_sess_trigger_close(s_srv, evicted); }
        ESP_LOGI(TAG, "ws client %d connected (slot %d)", fd, slot);
        return ESP_OK;
    }
    httpd_ws_frame_t f = { .type = HTTPD_WS_TYPE_TEXT };
    esp_err_t r = httpd_ws_recv_frame(req, &f, 0);
    if (r != ESP_OK) {                             // invalid/broken frame -> drop the client
        ws_drop_fd(httpd_req_to_sockfd(req));
        return r;                                  // non-OK makes httpd close the session
    }
    if (f.len) {
        if (f.len > 256) {                         // bound inbound frames; payload is unused
            ws_drop_fd(httpd_req_to_sockfd(req));
            return ESP_FAIL;                       // oversized -> close the session
        }
        uint8_t *b = calloc(1, f.len + 1);
        if (b) { f.payload = b; httpd_ws_recv_frame(req, &f, f.len); free(b); }
    }
    if (f.type == HTTPD_WS_TYPE_CLOSE) ws_drop_fd(httpd_req_to_sockfd(req));
    return ESP_OK;
}

typedef struct { int fd; char *data; } wsmsg_t;
static void ws_send_cb(void *arg) {                // runs on the httpd task
    wsmsg_t *m = arg;
    httpd_ws_frame_t f = { .type = HTTPD_WS_TYPE_TEXT, .payload = (uint8_t *)m->data, .len = strlen(m->data) };
    esp_err_t e = httpd_ws_send_frame_async(s_srv, m->fd, &f);
    int i = ws_slot_of(m->fd);
    if (i >= 0) {
        s_ws_busy[i] = false; s_ws_busy_ticks[i] = 0;  // this slot can be fed again
        if (e != ESP_OK) s_ws_fd[i] = 0;           // drop dead client
    }
    free(m->data); free(m);
}
static void ws_push_task(void *arg) {
    (void)arg;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(250));
        // Watchdog: a queued send whose work callback was dropped (e.g. under a
        // burst) would leave a slot busy forever and silently starve that client.
        // If a slot has stayed busy ~2 s, clear it so the next tick re-sends -- a
        // dead fd then errors out of ws_send_cb and frees the slot for good.
        for (int i = 0; i < WS_MAX; i++)
            if (s_ws_fd[i] && s_ws_busy[i] && ++s_ws_busy_ticks[i] > 8) { s_ws_busy[i] = false; s_ws_busy_ticks[i] = 0; }
        bool any = false;
        for (int i = 0; i < WS_MAX; i++) if (s_ws_fd[i] && !s_ws_busy[i]) any = true;
        if (!any) continue;                        // nobody idle -> skip this tick
        char *j = engine_live_json();
        if (!j) continue;
        // Splice any dashboard peer-subscription values (Phase 2) in before the
        // closing ']' so the browser reads peer points from this same /ws frame
        // instead of polling peers cross-origin.
        char *frame = j;
        char *sub = net_remote_subs_live_json();
        if (sub) {
            size_t jl = strlen(j);
            if (jl >= 1 && j[jl - 1] == ']') {
                size_t sl = strlen(sub);
                char *nb = malloc(jl + sl + 1);
                if (nb) {
                    memcpy(nb, j, jl - 1);          // "[....."  (drop ']')
                    memcpy(nb + jl - 1, sub, sl);   // ",{id:-2..}..."
                    nb[jl - 1 + sl] = ']';
                    nb[jl + sl] = '\0';
                    frame = nb;
                }
            }
            free(sub);
        }
        // Backpressure: queue at most ONE live frame per client at a time. If a
        // client's previous frame is still in flight (slow / stalled link), skip
        // it this tick instead of piling up strdup'd frames on the httpd queue --
        // that backlog is what made the wiresheet lag then jump.
        for (int i = 0; i < WS_MAX; i++) if (s_ws_fd[i] && !s_ws_busy[i]) {
            wsmsg_t *m = malloc(sizeof(*m));
            if (!m) break;
            m->fd = s_ws_fd[i]; m->data = strdup(frame);
            if (!m->data) { free(m); continue; }
            s_ws_busy[i] = true; s_ws_busy_ticks[i] = 0;
            if (httpd_queue_work(s_srv, ws_send_cb, m) != ESP_OK) {
                s_ws_busy[i] = false; free(m->data); free(m);
            }
        }
        if (frame != j) free(frame);
        free(j);
    }
}

// ---- Network data sharing (v1.6.0) ----------------------------------------
// GET /api/slotval?id=<id>&(idx=<idx>|slot=<name>) -> one live slot value, so a
// peer unit (or the dashboard) can read this unit's objects cross-origin.
static esp_err_t slotval_get(httpd_req_t *req) {
    httpd_resp_set_type(req, "application/json");
    cors(req); sec_headers(req);
    char q[128];
    int id = -1, idx = -1;
    char slot[OBJ_NAME_LEN] = {0};
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK) {
        char v[16];
        if (httpd_query_key_value(q, "id",  v, sizeof(v)) == ESP_OK) id  = atoi(v);
        if (httpd_query_key_value(q, "idx", v, sizeof(v)) == ESP_OK) idx = atoi(v);
        httpd_query_key_value(q, "slot", slot, sizeof(slot));
    }
    if (id < 0) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"missing id\"}");
    }
    float v = 0; bool is_bool = false;
    char sname[OBJ_NAME_LEN] = {0}, oname[OBJ_NAME_LEN] = {0};
    bool ok = engine_read_slot((uint16_t)id, idx, slot[0] ? slot : NULL,
                               &v, &is_bool, sname, sizeof(sname), oname, sizeof(oname));
    cJSON *r = cJSON_CreateObject();
    cJSON_AddBoolToObject(r, "ok", ok);
    if (ok) {
        cJSON_AddNumberToObject(r, "id", id);
        cJSON_AddStringToObject(r, "slot", sname);
        cJSON_AddStringToObject(r, "obj", oname);
        cJSON_AddStringToObject(r, "type", is_bool ? "bool" : "float");
        if (is_bool) cJSON_AddBoolToObject(r, "b", v != 0);
        else         cJSON_AddNumberToObject(r, "v", v);
    }
    char *s = cJSON_PrintUnformatted(r);
    cJSON_Delete(r);
    if (!ok) httpd_resp_set_status(req, "404 Not Found");
    esp_err_t re = httpd_resp_sendstr(req, s ? s : "{\"ok\":false}");
    free(s);
    return re;
}

// GET /api/peers -> discovered (mDNS) + saved-manual peer units on the LAN
static esp_err_t peers_get(httpd_req_t *req) {
    httpd_resp_set_type(req, "application/json");
    sec_headers(req);
    char *j = net_remote_peers_json();
    esp_err_t re = httpd_resp_sendstr(req, j ? j : "{\"peers\":[]}");
    free(j);
    return re;
}

// POST /api/peers {op:"add"|"del", ip, name?} -> edit the saved manual-peer list
// (persisted to NVS and shared by the wiresheet + dashboard device pickers).
static esp_err_t peers_post(httpd_req_t *req, char *buf, int total) {
    cJSON *j = cJSON_ParseWithLength(buf, total);
    if (!j) return fail(req, "400 Bad Request", "invalid JSON");
    const char *op   = cJSON_GetStringValue(cJSON_GetObjectItem(j, "op"));
    const char *ip   = cJSON_GetStringValue(cJSON_GetObjectItem(j, "ip"));
    const char *name = cJSON_GetStringValue(cJSON_GetObjectItem(j, "name"));
    esp_err_t e = ESP_FAIL;
    if (op && ip && !strcmp(op, "add"))      e = net_remote_manual_add(ip, name ? name : "");
    else if (op && ip && !strcmp(op, "del")) e = net_remote_manual_del(ip);
    cJSON_Delete(j);
    if (e == ESP_OK) return httpd_resp_sendstr(req, "{\"ok\":true}");
    return fail(req, "400 Bad Request", "bad op/ip or list full");
}

static bool ip4_parse(const char *s, uint8_t ip[4]) {
    int a, b, c, d; char extra;
    // %c after the quad catches trailing junk: "1.2.3.4" -> 4 fields (accept),
    // "1.2.3.4.5"/"1.2.3.4x" -> 5 (reject).
    if (!s || sscanf(s, "%d.%d.%d.%d%c", &a, &b, &c, &d, &extra) != 4) return false;
    if ((a | b | c | d) & ~0xff) return false;
    ip[0] = (uint8_t)a; ip[1] = (uint8_t)b; ip[2] = (uint8_t)c; ip[3] = (uint8_t)d;
    return true;
}

// POST /api/peersubs {"subs":[{"ip","id","idx"},...]} -> the dashboard's peer
// subscriptions. This unit subscribes to those peers and re-emits their values on
// its own /ws (as id:-2 elements), so the browser reads peers same-origin (Phase 2).
static esp_err_t peersubs_post(httpd_req_t *req, char *buf, int total) {
    (void)total;
    net_remote_set_subs(buf);
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

// POST /api/peerwrite {"ip":"a.b.c.d","id":N,"idx":M,"value":v} -> relay a dashboard
// write to a peer (same-origin from the browser; this unit forwards it).
static esp_err_t peerwrite_post(httpd_req_t *req, char *buf, int total) {
    cJSON *j = cJSON_ParseWithLength(buf, total);
    if (!j) return fail(req, "400 Bad Request", "invalid JSON");
    const char *ip = cJSON_GetStringValue(cJSON_GetObjectItem(j, "ip"));
    cJSON *jid = cJSON_GetObjectItem(j, "id");
    cJSON *jidx = cJSON_GetObjectItem(j, "idx");
    cJSON *jval = cJSON_GetObjectItem(j, "value");
    uint8_t ipb[4];
    bool ok = ip4_parse(ip, ipb) && cJSON_IsNumber(jid) && cJSON_IsNumber(jidx) && cJSON_IsNumber(jval) &&
              net_remote_relay_write(ipb, jid->valueint, jidx->valueint, (float)jval->valuedouble);
    cJSON_Delete(j);
    if (!ok) httpd_resp_set_status(req, "502 Bad Gateway");
    return httpd_resp_sendstr(req, ok ? "{\"ok\":true}" : "{\"ok\":false}");
}

#ifdef ESP_ENGINE_BOARD_IO
// POST /api/board {"ui":[ch,value|null]} or {"contact":[ch,bool]} -> what a terminal reads
// until the board hardware exists (board_io_bench.c). null = sensor fault.
static esp_err_t board_post(httpd_req_t *req, char *buf, int total) {
    cJSON *j = cJSON_ParseWithLength(buf, total);
    const cJSON *a = cJSON_GetObjectItem(j, "ui"), *c = cJSON_GetObjectItem(j, "contact");
    const cJSON *ch = cJSON_GetArrayItem(a ? a : c, 0), *v = cJSON_GetArrayItem(a ? a : c, 1);
    bool ok = cJSON_IsNumber(ch) &&
         (a ? (cJSON_IsNumber(v) || cJSON_IsNull(v)) && board_bench_ui(ch->valueint, cJSON_IsNull(v) ? NAN : (float)v->valuedouble)
            : cJSON_IsBool(v) && board_bench_contact(ch->valueint, cJSON_IsTrue(v)));
    cJSON_Delete(j);
    return answer(req, ok ? ESP_OK : ESP_FAIL, "bad terminal or value");
}
#endif

#ifdef ESP_ENGINE_AI_RELAY
// POST /api/relay {"key","body"} -> {"ok":true,"id":N}, then {"id":N} until "done" is true.
// For a browser on this PC only: the key would cross a network unencrypted.
static esp_err_t relay_post(httpd_req_t *req, char *buf, int total) {
    uint32_t ip = client_ip(req), id = 0;
    if (*(const uint8_t *)&ip != 127) return fail(req, "403 Forbidden", "OpenCode works only in a browser on the PC that runs the program");
    cJSON *j = cJSON_ParseWithLength(buf, total);
    const char *key = cJSON_GetStringValue(cJSON_GetObjectItem(j, "key")), *body = cJSON_GetStringValue(cJSON_GetObjectItem(j, "body"));
    const cJSON *jid = cJSON_GetObjectItem(j, "id");
    esp_err_t e;
    if (key && body) {
        const char *err = ai_relay_start(key, body, &id);
        char ok[40];
        snprintf(ok, sizeof ok, "{\"ok\":true,\"id\":%lu}", (unsigned long)id);
        e = err ? fail(req, "400 Bad Request", err) : httpd_resp_sendstr(req, ok);
    } else {
        bool good = cJSON_IsNumber(jid) && jid->valuedouble >= 1 && jid->valuedouble <= UINT32_MAX;
        char *s = good ? ai_relay_result((uint32_t)jid->valuedouble) : NULL;
        e = s ? httpd_resp_sendstr(req, s) : fail(req, "400 Bad Request", "no such AI request");
        free(s);
    }
    cJSON_Delete(j);
    return e;
}
#endif

void web_api_register(httpd_handle_t server) {
    s_srv = server;
    static const struct { const char *uri; esp_err_t (*fn)(httpd_req_t *); } gets[] = {
        { "/api/meta", meta_get },       { "/api/program", program_get }, { "/api/exec", exec_get },
        { "/api/bacnet", bacnet_get },   { "/api/dashboard", dashboard_get }, { "/api/slotval", slotval_get },
        { "/api/peers", peers_get },     { "/api/scripts", scripts_get }, { "/api/script", script_get_live },
    };
    static const struct { const char *uri; post_t p; } posts[] = {
        { "/api/program",   { program_post,   MAX_BODY } }, { "/api/dashboard", { dashboard_post, MAX_BODY } },
        { "/api/slot",      { slot_post,      512 } },      { "/api/expr",      { expr_post,      512 } },
        { "/api/edit",      { edit_post,      2048 } },     { "/api/script",    { script_post,    20000 } },
        { "/api/peers",     { peers_post,     256 } },      { "/api/peersubs",  { peersubs_post,  8192 } },
        { "/api/peerwrite", { peerwrite_post, 256 } },
#ifdef ESP_ENGINE_BOARD_IO
        { "/api/board",     { board_post,     128 } },
#endif
#ifdef ESP_ENGINE_AI_RELAY
        { "/api/relay",     { relay_post,     1 << 20 } },
#endif
    };
    for (size_t i = 0; i < sizeof gets / sizeof gets[0]; i++) {
        const httpd_uri_t u = { .uri = gets[i].uri, .method = HTTP_GET, .handler = gets[i].fn };
        httpd_register_uri_handler(server, &u);
    }
    for (size_t i = 0; i < sizeof posts / sizeof posts[0]; i++) {
        const httpd_uri_t u = { .uri = posts[i].uri, .method = HTTP_POST, .handler = post, .user_ctx = (void *)&posts[i].p };
        httpd_register_uri_handler(server, &u);
    }
    static const httpd_uri_t ws = { .uri = "/ws", .method = HTTP_GET, .handler = ws_handler, .is_websocket = true };
    httpd_register_uri_handler(server, &ws);
    // Pin the live-value broadcaster to the network core so its periodic JSON
    // build + async sends never land on the engine core.
    xTaskCreatePinnedToCore(ws_push_task, "ws_push", 4096, NULL, 4, NULL, CORE_NET);
    // Build the static meta JSON NOW, during init, while heap is plentiful. Building it
    // lazily on the first HTTP request can land at steady state (WS + net tasks live),
    // where the ~8 KB alloc may not fit -- on the S3 that left /api/meta permanently "{}"
    // and blanked the UI. Caching it here guarantees a complete catalog is ready.
    if (!s_meta_cache) s_meta_cache = build_meta_json();
    ESP_LOGI(TAG, "meta cache %s (free heap %u B)",
             s_meta_cache ? "built" : "FAILED", (unsigned)esp_get_free_heap_size());
    ESP_LOGI(TAG, "control-engine API + /ws registered");
}
