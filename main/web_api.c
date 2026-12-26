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
#include "auth_store.h"  // shared bearer / cluster token (v1.7)

static const char *TAG = "web_api";
#define MAX_BODY 65536   // a full 128-obj / 300-link program JSON is ~45 KB

// Cross-origin read access. Kept ONLY on the GETs a peer unit's design-time picker
// reads cross-origin (/api/meta, /api/program, /api/slotval); every other endpoint
// is same-origin and no longer advertises it (v1.6.1 hardening).
static void cors(httpd_req_t *req) {
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
}

// --- v1.6.1 hardening ------------------------------------------------------
// Defence-in-depth headers set on every reply.
static void sec_headers(httpd_req_t *req) {
    httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
}

// Classify a request by its Origin header against its Host:
//   0 = no Origin  -> non-browser client (a peer unit's esp_http_client / WS sends
//                     none) or a top-level navigation -> allow.
//   1 = Origin host == Host host -> same-origin browser request -> allow.
//  -1 = Origin host != Host       -> cross-site browser request -> block.
// Only hostnames are compared (any :port is ignored); the device serves on :80.
static int origin_state(httpd_req_t *req) {
    if (httpd_req_get_hdr_value_len(req, "Origin") == 0) return 0;
    char origin[128], host[80];
    if (httpd_req_get_hdr_value_str(req, "Origin", origin, sizeof origin) != ESP_OK) return -1;
    if (httpd_req_get_hdr_value_str(req, "Host",   host,   sizeof host)   != ESP_OK) return -1;
    const char *oh = strstr(origin, "://"); oh = oh ? oh + 3 : origin;
    size_t ol = 0; while (oh[ol]   && oh[ol]   != ':' && oh[ol] != '/') ol++;
    size_t hl = 0; while (host[hl] && host[hl] != ':')                  hl++;
    return (ol == hl && strncasecmp(oh, host, hl) == 0) ? 1 : -1;
}

// CSRF guard for state-changing (POST) endpoints: reject a cross-site browser
// request. The UI only ever POSTs same-origin, and device-to-device writes carry
// no Origin, so both pass; a drive-by page on another origin is rejected. Returns
// true if it already sent the 403 (handler should just return).
static bool csrf_blocked(httpd_req_t *req) {
    if (origin_state(req) != -1) return false;
    httpd_resp_set_status(req, "403 Forbidden");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"cross-site request blocked\"}");
    return true;
}

// --- v1.7 auth -------------------------------------------------------------
// Bearer-token gate for state-changing endpoints. OPEN until a token is
// provisioned (auth_enabled() == false); once set, a write must carry
// "Authorization: Bearer <token>" (the shared cluster key). Peer units send the
// same header on device-to-device writes. Returns true (and sends 401) if blocked.
static bool auth_blocked(httpd_req_t *req) {
    if (!auth_enabled()) return false;
    char hdr[AUTH_TOKEN_MAXLEN + 16];
    const char *tok = NULL;
    if (httpd_req_get_hdr_value_str(req, "Authorization", hdr, sizeof hdr) == ESP_OK &&
        strncasecmp(hdr, "Bearer ", 7) == 0)
        tok = hdr + 7;
    if (auth_match(tok)) return false;
    httpd_resp_set_status(req, "401 Unauthorized");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"auth required\"}");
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
    if (limited) {
        httpd_resp_set_status(req, "429 Too Many Requests");
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"rate limited\"}");
    }
    return limited;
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
    cors(req); sec_headers(req);
    esp_err_t e = httpd_resp_sendstr(req, s ? s : "{}");
    free(s);
    return e;
}

// POST /api/program -> validate + apply + persist
static esp_err_t program_post(httpd_req_t *req) {
    httpd_resp_set_type(req, "application/json");
    sec_headers(req);
    if (csrf_blocked(req)) return ESP_OK;
    if (rate_limited(req)) return ESP_OK;
    if (auth_blocked(req)) return ESP_OK;

    int total = req->content_len;
    if (total <= 0 || total > MAX_BODY) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"bad body size\"}");
    }
    char *buf = malloc(total + 1);
    if (!buf) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"out of memory\"}");
    }
    int got = 0;
    while (got < total) {
        int r = httpd_req_recv(req, buf + got, total - got);
        if (r <= 0) { free(buf); httpd_resp_set_status(req, "400 Bad Request");
                      return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"receive failed\"}"); }
        got += r;
    }
    buf[total] = '\0';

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
    free(buf);

    if (e == ESP_OK) {
        snprintf(q, sizeof q, "{\"ok\":true,\"rev\":%u}", (unsigned)engine_rev());
        return httpd_resp_sendstr(req, q);
    }

    cJSON *r = cJSON_CreateObject();
    cJSON_AddBoolToObject(r, "ok", false);
    cJSON_AddStringToObject(r, "error", err[0] ? err : "apply failed");
    char *s = cJSON_PrintUnformatted(r);
    cJSON_Delete(r);
    httpd_resp_set_status(req, e == ESP_ERR_INVALID_STATE ? "409 Conflict" : "400 Bad Request");
    esp_err_t re = httpd_resp_sendstr(req, s ? s : "{\"ok\":false}");
    free(s);
    return re;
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
static esp_err_t dashboard_post(httpd_req_t *req) {
    httpd_resp_set_type(req, "application/json");
    sec_headers(req);
    if (csrf_blocked(req)) return ESP_OK;
    if (rate_limited(req)) return ESP_OK;
    if (auth_blocked(req)) return ESP_OK;
    int total = req->content_len;
    if (total <= 0 || total > MAX_BODY) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"bad body size\"}");
    }
    char *buf = malloc(total + 1);
    if (!buf) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"out of memory\"}");
    }
    int got = 0;
    while (got < total) {
        int r = httpd_req_recv(req, buf + got, total - got);
        if (r <= 0) { free(buf); httpd_resp_set_status(req, "400 Bad Request");
                      return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"receive failed\"}"); }
        got += r;
    }
    buf[total] = '\0';
    esp_err_t e = dash_save(buf, total);
    free(buf);
    if (e == ESP_OK) return httpd_resp_sendstr(req, "{\"ok\":true}");
    httpd_resp_set_status(req, "500 Internal Server Error");
    return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"save failed\"}");
}

// POST /api/slot {id, slot, value} -> live-edit one slot (no reprogram)
static esp_err_t slot_post(httpd_req_t *req) {
    httpd_resp_set_type(req, "application/json");
    sec_headers(req);
    if (csrf_blocked(req)) return ESP_OK;
    if (rate_limited(req)) return ESP_OK;
    if (auth_blocked(req)) return ESP_OK;
    int total = req->content_len;
    if (total <= 0 || total > 512) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"bad body\"}");
    }
    char buf[513];
    int got = 0;
    while (got < total) {
        int r = httpd_req_recv(req, buf + got, total - got);
        if (r <= 0) { httpd_resp_set_status(req, "400 Bad Request");
                      return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"recv\"}"); }
        got += r;
    }
    buf[total] = '\0';
    cJSON *j = cJSON_ParseWithLength(buf, total);
    if (!j) { httpd_resp_set_status(req, "400 Bad Request");
              return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"invalid JSON\"}"); }
    cJSON *jid = cJSON_GetObjectItem(j, "id");
    const char *slot = cJSON_GetStringValue(cJSON_GetObjectItem(j, "slot"));
    cJSON *jidx = cJSON_GetObjectItem(j, "idx");   // alternative to slot name (RemoteOutput writes)
    cJSON *jv = cJSON_GetObjectItem(j, "value");
    double val = cJSON_IsBool(jv) ? (cJSON_IsTrue(jv) ? 1 : 0) : (cJSON_IsNumber(jv) ? jv->valuedouble : 0);
    char err[128] = {0};
    esp_err_t e;
    if (cJSON_IsNumber(jid) && slot)
        e = engine_set_slot((uint16_t)jid->valuedouble, slot, val, err, sizeof(err));
    else if (cJSON_IsNumber(jid) && cJSON_IsNumber(jidx))
        e = engine_set_slot_idx((uint16_t)jid->valuedouble, (int)jidx->valuedouble, val, err, sizeof(err));
    else { snprintf(err, sizeof(err), "missing id/slot"); e = ESP_FAIL; }
    cJSON_Delete(j);
    if (e == ESP_OK) return httpd_resp_sendstr(req, "{\"ok\":true}");
    httpd_resp_set_status(req, "400 Bad Request");
    cJSON *r = cJSON_CreateObject();
    cJSON_AddBoolToObject(r, "ok", false);
    cJSON_AddStringToObject(r, "error", err[0] ? err : "failed");
    char *s = cJSON_PrintUnformatted(r);
    cJSON_Delete(r);
    esp_err_t re = httpd_resp_sendstr(req, s ? s : "{\"ok\":false}");
    free(s);
    return re;
}

// POST /api/expr {id, expr} -> live-edit a Formula object's expression (no reprogram).
// A bad expression is rejected with the engine's columned reason.
static esp_err_t expr_post(httpd_req_t *req) {
    httpd_resp_set_type(req, "application/json");
    sec_headers(req);
    if (csrf_blocked(req)) return ESP_OK;
    if (rate_limited(req)) return ESP_OK;
    if (auth_blocked(req)) return ESP_OK;
    int total = req->content_len;
    if (total <= 0 || total > 512) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"bad body\"}");
    }
    char buf[513];
    int got = 0;
    while (got < total) {
        int r = httpd_req_recv(req, buf + got, total - got);
        if (r <= 0) { httpd_resp_set_status(req, "400 Bad Request");
                      return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"recv\"}"); }
        got += r;
    }
    buf[total] = '\0';
    cJSON *j = cJSON_ParseWithLength(buf, total);
    if (!j) { httpd_resp_set_status(req, "400 Bad Request");
              return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"invalid JSON\"}"); }
    cJSON *jid = cJSON_GetObjectItem(j, "id");
    const char *expr = cJSON_GetStringValue(cJSON_GetObjectItem(j, "expr"));
    char err[128] = {0};
    esp_err_t e;
    if (cJSON_IsNumber(jid)) e = engine_set_expr((uint16_t)jid->valuedouble, expr ? expr : "", err, sizeof(err));
    else { snprintf(err, sizeof(err), "missing id"); e = ESP_FAIL; }
    cJSON_Delete(j);
    if (e == ESP_OK) return httpd_resp_sendstr(req, "{\"ok\":true}");
    httpd_resp_set_status(req, "400 Bad Request");
    cJSON *r = cJSON_CreateObject();
    cJSON_AddBoolToObject(r, "ok", false);
    cJSON_AddStringToObject(r, "error", err[0] ? err : "failed");
    char *s = cJSON_PrintUnformatted(r);
    cJSON_Delete(r);
    esp_err_t re = httpd_resp_sendstr(req, s ? s : "{\"ok\":false}");
    free(s);
    return re;
}

// GET /api/scripts -> the slots of every script; GET /api/script?id=N -> what one object is doing now
static esp_err_t send_json(httpd_req_t *req, char *s) {
    httpd_resp_set_type(req, "application/json");
    cors(req); sec_headers(req);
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
static esp_err_t script_post(httpd_req_t *req) {
    httpd_resp_set_type(req, "application/json");
    sec_headers(req);
    if (csrf_blocked(req)) return ESP_OK;
    if (rate_limited(req)) return ESP_OK;
    if (auth_blocked(req)) return ESP_OK;
    int total = req->content_len, got = 0;
    char *buf = total > 0 && total <= 20000 ? malloc((size_t)total + 1) : NULL;
    while (buf && got < total) {
        int r = httpd_req_recv(req, buf + got, total - got);
        if (r <= 0) break;
        got += r;
    }
    cJSON *j = buf && got == total ? cJSON_ParseWithLength(buf, total) : NULL;
    free(buf);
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
static esp_err_t edit_post(httpd_req_t *req) {
    httpd_resp_set_type(req, "application/json");
    sec_headers(req);
    if (csrf_blocked(req)) return ESP_OK;
    if (rate_limited(req)) return ESP_OK;
    if (auth_blocked(req)) return ESP_OK;
    int total = req->content_len;
    if (total <= 0 || total > 2048) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"bad body\"}");
    }
    char *buf = malloc((size_t)total + 1);
    if (!buf) { httpd_resp_set_status(req, "500 Internal Server Error"); return httpd_resp_sendstr(req, "{\"ok\":false}"); }
    int got = 0;
    while (got < total) {
        int r = httpd_req_recv(req, buf + got, total - got);
        if (r <= 0) { free(buf); httpd_resp_set_status(req, "400 Bad Request"); return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"recv\"}"); }
        got += r;
    }
    buf[total] = '\0';
    cJSON *j = cJSON_ParseWithLength(buf, total);
    free(buf);
    if (!j) { httpd_resp_set_status(req, "400 Bad Request"); return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"invalid JSON\"}"); }
    const char *op = cJSON_GetStringValue(cJSON_GetObjectItem(j, "op"));
    char err[128] = {0};
    esp_err_t e = ESP_FAIL;
    if (!op) snprintf(err, sizeof err, "missing op");
    else if (!strcmp(op, "addObj")) e = engine_add_object(cJSON_GetObjectItem(j, "obj"), err, sizeof err);
    else if (!strcmp(op, "delObj")) { cJSON *id = cJSON_GetObjectItem(j, "id"); if (cJSON_IsNumber(id)) e = engine_del_object((uint16_t)id->valuedouble, err, sizeof err); else snprintf(err, sizeof err, "missing id"); }
    else if (!strcmp(op, "addLink")) e = engine_add_link(cJSON_GetObjectItem(j, "link"), err, sizeof err);
    else if (!strcmp(op, "delLink")) {
        cJSON *lk = cJSON_GetObjectItem(j, "link"); if (!lk) lk = j;
        cJSON *d = cJSON_GetObjectItem(lk, "dst"); const char *ds = cJSON_GetStringValue(cJSON_GetObjectItem(lk, "dstSlot"));
        if (cJSON_IsNumber(d) && ds) e = engine_del_link((uint16_t)d->valuedouble, ds, err, sizeof err); else snprintf(err, sizeof err, "missing dst/dstSlot");
    }
    else if (!strcmp(op, "move")) {
        cJSON *id = cJSON_GetObjectItem(j, "id"), *x = cJSON_GetObjectItem(j, "x"), *y = cJSON_GetObjectItem(j, "y");
        if (cJSON_IsNumber(id) && cJSON_IsNumber(x) && cJSON_IsNumber(y)) e = engine_move_object((uint16_t)id->valuedouble, (int)x->valuedouble, (int)y->valuedouble, err, sizeof err);
        else snprintf(err, sizeof err, "missing id/x/y");
    }
    else if (!strcmp(op, "rename")) {
        cJSON *id = cJSON_GetObjectItem(j, "id"); const char *nm = cJSON_GetStringValue(cJSON_GetObjectItem(j, "name"));
        if (cJSON_IsNumber(id) && nm) e = engine_rename_object((uint16_t)id->valuedouble, nm, err, sizeof err); else snprintf(err, sizeof err, "missing id/name");
    }
    else if (!strcmp(op, "scan")) {
        cJSON *ms = cJSON_GetObjectItem(j, "ms"); if (cJSON_IsNumber(ms)) e = engine_set_scan_ms((uint32_t)ms->valuedouble); else snprintf(err, sizeof err, "missing ms");
    }
    else snprintf(err, sizeof err, "unknown op '%s'", op);
    cJSON_Delete(j);
    if (e == ESP_OK) return httpd_resp_sendstr(req, "{\"ok\":true}");
    httpd_resp_set_status(req, "400 Bad Request");
    cJSON *r = cJSON_CreateObject();
    cJSON_AddBoolToObject(r, "ok", false);
    cJSON_AddStringToObject(r, "error", err[0] ? err : "failed");
    char *s = cJSON_PrintUnformatted(r);
    cJSON_Delete(r);
    esp_err_t re = httpd_resp_sendstr(req, s ? s : "{\"ok\":false}");
    free(s);
    return re;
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
        if (origin_state(req) == -1) return ESP_FAIL;  // reject cross-site /ws hijack (peers send no Origin)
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
static esp_err_t peers_post(httpd_req_t *req) {
    httpd_resp_set_type(req, "application/json");
    sec_headers(req);
    if (csrf_blocked(req)) return ESP_OK;
    if (rate_limited(req)) return ESP_OK;
    if (auth_blocked(req)) return ESP_OK;
    int total = req->content_len;
    if (total <= 0 || total > 256) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"bad body\"}");
    }
    char buf[257];
    int got = 0;
    while (got < total) {
        int r = httpd_req_recv(req, buf + got, total - got);
        if (r <= 0) { httpd_resp_set_status(req, "400 Bad Request");
                      return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"recv\"}"); }
        got += r;
    }
    buf[total] = '\0';
    cJSON *j = cJSON_ParseWithLength(buf, total);
    if (!j) { httpd_resp_set_status(req, "400 Bad Request");
              return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"invalid JSON\"}"); }
    const char *op   = cJSON_GetStringValue(cJSON_GetObjectItem(j, "op"));
    const char *ip   = cJSON_GetStringValue(cJSON_GetObjectItem(j, "ip"));
    const char *name = cJSON_GetStringValue(cJSON_GetObjectItem(j, "name"));
    esp_err_t e = ESP_FAIL;
    if (op && ip && !strcmp(op, "add"))      e = net_remote_manual_add(ip, name ? name : "");
    else if (op && ip && !strcmp(op, "del")) e = net_remote_manual_del(ip);
    cJSON_Delete(j);
    if (e == ESP_OK) return httpd_resp_sendstr(req, "{\"ok\":true}");
    httpd_resp_set_status(req, "400 Bad Request");
    return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"bad op/ip or list full\"}");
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
static esp_err_t peersubs_post(httpd_req_t *req) {
    httpd_resp_set_type(req, "application/json");
    sec_headers(req);
    if (csrf_blocked(req)) return ESP_OK;
    if (rate_limited(req)) return ESP_OK;
    if (auth_blocked(req)) return ESP_OK;
    int total = req->content_len;
    if (total < 0 || total > 8192) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"bad body\"}");
    }
    char *buf = malloc((size_t)total + 1);
    if (!buf) { httpd_resp_set_status(req, "500 Internal Server Error"); return httpd_resp_sendstr(req, "{\"ok\":false}"); }
    int got = 0;
    while (got < total) {
        int r = httpd_req_recv(req, buf + got, total - got);
        if (r <= 0) { free(buf); httpd_resp_set_status(req, "400 Bad Request"); return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"recv\"}"); }
        got += r;
    }
    buf[total] = '\0';
    net_remote_set_subs(buf);
    free(buf);
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

// POST /api/peerwrite {"ip":"a.b.c.d","id":N,"idx":M,"value":v} -> relay a dashboard
// write to a peer (same-origin from the browser; this unit forwards it).
static esp_err_t peerwrite_post(httpd_req_t *req) {
    httpd_resp_set_type(req, "application/json");
    sec_headers(req);
    if (csrf_blocked(req)) return ESP_OK;
    if (rate_limited(req)) return ESP_OK;
    if (auth_blocked(req)) return ESP_OK;
    int total = req->content_len;
    if (total <= 0 || total > 256) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"bad body\"}");
    }
    char buf[257];
    int got = 0;
    while (got < total) {
        int r = httpd_req_recv(req, buf + got, total - got);
        if (r <= 0) { httpd_resp_set_status(req, "400 Bad Request"); return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"recv\"}"); }
        got += r;
    }
    buf[total] = '\0';
    cJSON *j = cJSON_ParseWithLength(buf, total);
    if (!j) { httpd_resp_set_status(req, "400 Bad Request"); return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"invalid JSON\"}"); }
    const char *ip = cJSON_GetStringValue(cJSON_GetObjectItem(j, "ip"));
    cJSON *jid = cJSON_GetObjectItem(j, "id");
    cJSON *jidx = cJSON_GetObjectItem(j, "idx");
    cJSON *jval = cJSON_GetObjectItem(j, "value");
    uint8_t ipb[4];
    bool ok = ip4_parse(ip, ipb) && cJSON_IsNumber(jid) && cJSON_IsNumber(jidx) && cJSON_IsNumber(jval) &&
              net_remote_relay_write(ipb, (int)jid->valuedouble, (int)jidx->valuedouble, (float)jval->valuedouble);
    cJSON_Delete(j);
    if (!ok) httpd_resp_set_status(req, "502 Bad Gateway");
    return httpd_resp_sendstr(req, ok ? "{\"ok\":true}" : "{\"ok\":false}");
}

#ifdef ESP_ENGINE_BOARD_IO
// POST /api/board {"ui":[ch,value|null]} or {"contact":[ch,bool]} -> what a terminal reads
// until the board hardware exists (board_io_bench.c). null = sensor fault.
static esp_err_t board_post(httpd_req_t *req) {
    httpd_resp_set_type(req, "application/json");
    sec_headers(req);
    if (csrf_blocked(req)) return ESP_OK;
    if (rate_limited(req)) return ESP_OK;
    if (auth_blocked(req)) return ESP_OK;
    char buf[129];
    int total = req->content_len, got = 0;
    bool ok = total > 0 && total < (int)sizeof buf;
    while (ok && got < total) {
        int r = httpd_req_recv(req, buf + got, total - got);
        if (r <= 0) ok = false; else got += r;
    }
    cJSON *j = ok ? cJSON_ParseWithLength(buf, total) : NULL;
    const cJSON *a = cJSON_GetObjectItem(j, "ui"), *c = cJSON_GetObjectItem(j, "contact");
    const cJSON *ch = cJSON_GetArrayItem(a ? a : c, 0), *v = cJSON_GetArrayItem(a ? a : c, 1);
    ok = cJSON_IsNumber(ch) &&
         (a ? (cJSON_IsNumber(v) || cJSON_IsNull(v)) && board_bench_ui(ch->valueint, cJSON_IsNull(v) ? NAN : (float)v->valuedouble)
            : cJSON_IsBool(v) && board_bench_contact(ch->valueint, cJSON_IsTrue(v)));
    cJSON_Delete(j);
    if (ok) return httpd_resp_sendstr(req, "{\"ok\":true}");
    httpd_resp_set_status(req, "400 Bad Request");
    return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"bad terminal or value\"}");
}
#endif

void web_api_register(httpd_handle_t server) {
    s_srv = server;
    static const httpd_uri_t meta  = { .uri = "/api/meta",    .method = HTTP_GET,  .handler = meta_get };
    static const httpd_uri_t pget  = { .uri = "/api/program", .method = HTTP_GET,  .handler = program_get };
    static const httpd_uri_t xget  = { .uri = "/api/exec",    .method = HTTP_GET,  .handler = exec_get };
    static const httpd_uri_t ppost = { .uri = "/api/program", .method = HTTP_POST, .handler = program_post };
    static const httpd_uri_t bac   = { .uri = "/api/bacnet",  .method = HTTP_GET,  .handler = bacnet_get };
    static const httpd_uri_t slot  = { .uri = "/api/slot",    .method = HTTP_POST, .handler = slot_post };
    static const httpd_uri_t dget  = { .uri = "/api/dashboard", .method = HTTP_GET,  .handler = dashboard_get };
    static const httpd_uri_t dpost = { .uri = "/api/dashboard", .method = HTTP_POST, .handler = dashboard_post };
    static const httpd_uri_t ws    = { .uri = "/ws", .method = HTTP_GET, .handler = ws_handler, .is_websocket = true };
    static const httpd_uri_t sval  = { .uri = "/api/slotval",  .method = HTTP_GET,  .handler = slotval_get };
    static const httpd_uri_t peerg = { .uri = "/api/peers",    .method = HTTP_GET,  .handler = peers_get };
    static const httpd_uri_t peerp = { .uri = "/api/peers",    .method = HTTP_POST, .handler = peers_post };
    static const httpd_uri_t psubs = { .uri = "/api/peersubs", .method = HTTP_POST, .handler = peersubs_post };
    static const httpd_uri_t pwr   = { .uri = "/api/peerwrite",.method = HTTP_POST, .handler = peerwrite_post };
    static const httpd_uri_t edit  = { .uri = "/api/edit",     .method = HTTP_POST, .handler = edit_post };
    static const httpd_uri_t xpr   = { .uri = "/api/expr",     .method = HTTP_POST, .handler = expr_post };
    httpd_register_uri_handler(server, &meta);
    httpd_register_uri_handler(server, &pget);
    httpd_register_uri_handler(server, &xget);
    httpd_register_uri_handler(server, &ppost);
    httpd_register_uri_handler(server, &bac);
    httpd_register_uri_handler(server, &slot);
    httpd_register_uri_handler(server, &dget);
    httpd_register_uri_handler(server, &dpost);
    httpd_register_uri_handler(server, &ws);
    httpd_register_uri_handler(server, &sval);
    httpd_register_uri_handler(server, &peerg);
    httpd_register_uri_handler(server, &peerp);
    httpd_register_uri_handler(server, &psubs);
    httpd_register_uri_handler(server, &pwr);
    httpd_register_uri_handler(server, &edit);
    httpd_register_uri_handler(server, &xpr);
    static const httpd_uri_t scrs  = { .uri = "/api/scripts",  .method = HTTP_GET,  .handler = scripts_get };
    static const httpd_uri_t scrg  = { .uri = "/api/script",   .method = HTTP_GET,  .handler = script_get_live };
    static const httpd_uri_t scrp  = { .uri = "/api/script",   .method = HTTP_POST, .handler = script_post };
    httpd_register_uri_handler(server, &scrs);
    httpd_register_uri_handler(server, &scrg);
    httpd_register_uri_handler(server, &scrp);
#ifdef ESP_ENGINE_BOARD_IO
    static const httpd_uri_t board = { .uri = "/api/board",    .method = HTTP_POST, .handler = board_post };
    httpd_register_uri_handler(server, &board);
#endif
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
