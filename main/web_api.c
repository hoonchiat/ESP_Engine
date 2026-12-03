// web_api.c - control-engine REST API handlers.
#include "web_api.h"

#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "cJSON.h"

#include "engine.h"
#include "objects.h"
#include "bacnet_bridge.h"
#include "dash_store.h"

static const char *TAG = "web_api";
#define MAX_BODY 65536   // a full 128-obj / 300-link program JSON is ~45 KB

static void cors(httpd_req_t *req) {
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
}

// GET /api/meta -> object-type catalog + valid pin lists
static esp_err_t meta_get(httpd_req_t *req) {
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "chip", CONFIG_IDF_TARGET);   // "esp32c6" | "esp32" ...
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

    // program capacity, so the wiresheet can show counts vs the real limits
    cJSON_AddNumberToObject(root, "maxObjs", MAX_OBJS);
    cJSON_AddNumberToObject(root, "maxLinks", MAX_LINKS);

    char *s = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    httpd_resp_set_type(req, "application/json");
    cors(req);
    esp_err_t e = httpd_resp_sendstr(req, s ? s : "{}");
    free(s);
    return e;
}

// GET /api/program -> current graph
static esp_err_t program_get(httpd_req_t *req) {
    char *s = engine_program_json();
    httpd_resp_set_type(req, "application/json");
    cors(req);
    esp_err_t e = httpd_resp_sendstr(req, s ? s : "{}");
    free(s);
    return e;
}

// POST /api/program -> validate + apply + persist
static esp_err_t program_post(httpd_req_t *req) {
    httpd_resp_set_type(req, "application/json");
    cors(req);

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

    char err[80] = {0};
    esp_err_t e = engine_apply_json(buf, total, err, sizeof(err));
    free(buf);

    if (e == ESP_OK) return httpd_resp_sendstr(req, "{\"ok\":true}");

    cJSON *r = cJSON_CreateObject();
    cJSON_AddBoolToObject(r, "ok", false);
    cJSON_AddStringToObject(r, "error", err[0] ? err : "apply failed");
    char *s = cJSON_PrintUnformatted(r);
    cJSON_Delete(r);
    httpd_resp_set_status(req, "400 Bad Request");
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
    cors(req);
    esp_err_t e = httpd_resp_sendstr(req, s ? s : "{}");
    free(s);
    return e;
}

// GET /api/dashboard -> stored dashboard layout blob (opaque to the firmware)
static esp_err_t dashboard_get(httpd_req_t *req) {
    httpd_resp_set_type(req, "application/json");
    cors(req);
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
    cors(req);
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
    cors(req);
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
    cJSON *jv = cJSON_GetObjectItem(j, "value");
    double val = cJSON_IsBool(jv) ? (cJSON_IsTrue(jv) ? 1 : 0) : (cJSON_IsNumber(jv) ? jv->valuedouble : 0);
    char err[64] = {0};
    esp_err_t e = (cJSON_IsNumber(jid) && slot)
        ? engine_set_slot((uint16_t)jid->valuedouble, slot, val, err, sizeof(err))
        : (snprintf(err, sizeof(err), "missing id/slot"), ESP_FAIL);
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
#define WS_MAX 4
static httpd_handle_t s_srv = NULL;
static int s_ws_fd[WS_MAX];            // 0 == free slot (real socket fds are > 0)
static volatile bool s_ws_busy[WS_MAX]; // a live frame is queued/in-flight for this slot

static int ws_slot_of(int fd) {
    for (int i = 0; i < WS_MAX; i++) if (s_ws_fd[i] == fd) return i;
    return -1;
}
static void ws_drop_fd(int fd) {
    for (int i = 0; i < WS_MAX; i++) if (s_ws_fd[i] == fd) { s_ws_fd[i] = 0; s_ws_busy[i] = false; }
}

// GET /ws -> upgrade; track client fd, drain inbound frames.
static esp_err_t ws_handler(httpd_req_t *req) {
    if (req->method == HTTP_GET) {                 // handshake completed by framework
        int fd = httpd_req_to_sockfd(req);
        for (int i = 0; i < WS_MAX; i++) if (s_ws_fd[i] == 0) { s_ws_fd[i] = fd; s_ws_busy[i] = false; break; }
        ESP_LOGI(TAG, "ws client %d connected", fd);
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
        s_ws_busy[i] = false;                      // this slot can be fed again
        if (e != ESP_OK) s_ws_fd[i] = 0;           // drop dead client
    }
    free(m->data); free(m);
}
static void ws_push_task(void *arg) {
    (void)arg;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(250));
        bool any = false;
        for (int i = 0; i < WS_MAX; i++) if (s_ws_fd[i] && !s_ws_busy[i]) any = true;
        if (!any) continue;                        // nobody idle -> skip this tick
        char *j = engine_live_json();
        if (!j) continue;
        // Backpressure: queue at most ONE live frame per client at a time. If a
        // client's previous frame is still in flight (slow / stalled link), skip
        // it this tick instead of piling up strdup'd frames on the httpd queue --
        // that backlog is what made the wiresheet lag then jump.
        for (int i = 0; i < WS_MAX; i++) if (s_ws_fd[i] && !s_ws_busy[i]) {
            wsmsg_t *m = malloc(sizeof(*m));
            if (!m) break;
            m->fd = s_ws_fd[i]; m->data = strdup(j);
            if (!m->data) { free(m); continue; }
            s_ws_busy[i] = true;
            if (httpd_queue_work(s_srv, ws_send_cb, m) != ESP_OK) {
                s_ws_busy[i] = false; free(m->data); free(m);
            }
        }
        free(j);
    }
}

void web_api_register(httpd_handle_t server) {
    s_srv = server;
    static const httpd_uri_t meta  = { .uri = "/api/meta",    .method = HTTP_GET,  .handler = meta_get };
    static const httpd_uri_t pget  = { .uri = "/api/program", .method = HTTP_GET,  .handler = program_get };
    static const httpd_uri_t ppost = { .uri = "/api/program", .method = HTTP_POST, .handler = program_post };
    static const httpd_uri_t bac   = { .uri = "/api/bacnet",  .method = HTTP_GET,  .handler = bacnet_get };
    static const httpd_uri_t slot  = { .uri = "/api/slot",    .method = HTTP_POST, .handler = slot_post };
    static const httpd_uri_t dget  = { .uri = "/api/dashboard", .method = HTTP_GET,  .handler = dashboard_get };
    static const httpd_uri_t dpost = { .uri = "/api/dashboard", .method = HTTP_POST, .handler = dashboard_post };
    static const httpd_uri_t ws    = { .uri = "/ws", .method = HTTP_GET, .handler = ws_handler, .is_websocket = true };
    httpd_register_uri_handler(server, &meta);
    httpd_register_uri_handler(server, &pget);
    httpd_register_uri_handler(server, &ppost);
    httpd_register_uri_handler(server, &bac);
    httpd_register_uri_handler(server, &slot);
    httpd_register_uri_handler(server, &dget);
    httpd_register_uri_handler(server, &dpost);
    httpd_register_uri_handler(server, &ws);
    xTaskCreate(ws_push_task, "ws_push", 4096, NULL, 4, NULL);
    ESP_LOGI(TAG, "control-engine API + /ws registered");
}
