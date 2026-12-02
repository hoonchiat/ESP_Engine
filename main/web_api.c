// web_api.c - control-engine REST API handlers.
#include "web_api.h"

#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "cJSON.h"

#include "engine.h"
#include "objects.h"

static const char *TAG = "web_api";
#define MAX_BODY 32768

static void cors(httpd_req_t *req) {
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
}

// GET /api/meta -> object-type catalog + valid pin lists
static esp_err_t meta_get(httpd_req_t *req) {
    cJSON *root = cJSON_CreateObject();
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

void web_api_register(httpd_handle_t server) {
    static const httpd_uri_t meta  = { .uri = "/api/meta",    .method = HTTP_GET,  .handler = meta_get };
    static const httpd_uri_t pget  = { .uri = "/api/program", .method = HTTP_GET,  .handler = program_get };
    static const httpd_uri_t ppost = { .uri = "/api/program", .method = HTTP_POST, .handler = program_post };
    httpd_register_uri_handler(server, &meta);
    httpd_register_uri_handler(server, &pget);
    httpd_register_uri_handler(server, &ppost);
    ESP_LOGI(TAG, "control-engine API registered");
}
