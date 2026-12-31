// web_server.c - esp_http_server serving an embedded status page + /api/status.
#include "web_server.h"

#include <stdio.h>
#include <string.h>

#include "esp_http_server.h"
#include "esp_chip_info.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "esp_log.h"

#include "wifi_manager.h"
#include "web_api.h"
#include "app_cores.h"   // CORE_NET task affinity (no-op on single-core)

static const char *TAG = "web";
static httpd_handle_t s_server = NULL;

// Embedded UI assets, gzipped (main/CMakeLists.txt; port/win/tools/gen_assets.py).
#define ASSET(sym) \
    extern const char sym##_start[] asm("_binary_" #sym "_start"); \
    extern const uint32_t sym##_length asm(#sym "_length")
ASSET(index_html_gz);
ASSET(app_js_gz);
ASSET(route_js_gz);
ASSET(dashboard_js_gz);
ASSET(style_css_gz);
ASSET(ide_js_gz);
ASSET(favicon_ico_gz);
ASSET(ai_sim_wasm_gz);        // the engine for the script editor and the AI
#ifdef ESP_ENGINE_BOARD_IO
ASSET(ai_js_gz);
#endif

// Escape a string into a JSON-safe buffer (handles " and \ and control chars).
static void json_escape(const char *in, char *out, size_t out_len)
{
    size_t o = 0;
    for (size_t i = 0; in[i] != '\0' && o + 2 < out_len; i++) {
        char c = in[i];
        if (c == '"' || c == '\\') {
            out[o++] = '\\';
            out[o++] = c;
        } else if ((unsigned char)c < 0x20) {
            // skip control characters
        } else {
            out[o++] = c;
        }
    }
    out[o] = '\0';
}

// Defence-in-depth header on every asset reply (v1.6.1 hardening).
static void nosniff(httpd_req_t *req)
{
    httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
}

static esp_err_t send_asset(httpd_req_t *req, const char *type, const char *data, uint32_t len)
{
    httpd_resp_set_type(req, type);
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    nosniff(req);
    return httpd_resp_send(req, data, (ssize_t)len);
}

// GET / -> wiresheet page
static esp_err_t root_handler(httpd_req_t *req)
{
    httpd_resp_set_hdr(req, "X-Frame-Options", "DENY");   // legacy clickjacking defence
    // Only this unit's own files run as scripts, so text from a sheet, a peer or the AI can
    // never become code next to the token and the AI key. The hash is that of the one script
    // inside index.html (`npm test` tells when it changed); wasm is the engine simulator.
    // No connect-src: the page talks to peers and to the AI service the user chose.
    httpd_resp_set_hdr(req, "Content-Security-Policy",
        "script-src 'self' 'wasm-unsafe-eval' 'sha256-hC3yOt//dC/0Th/9BusU0OH8Nk68FwdUg+xWMKoa6Tk='; "
        "object-src 'none'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'");
    httpd_resp_set_hdr(req, "Referrer-Policy", "no-referrer");
    return send_asset(req, "text/html", index_html_gz_start, index_html_gz_length);
}

// GET /app.js, GET /style.css, ... -> embedded UI assets
#define ASSET_HANDLER(name, sym, type) \
    static esp_err_t name(httpd_req_t *req) { return send_asset(req, type, sym##_start, sym##_length); }
ASSET_HANDLER(app_js_handler,       app_js_gz,       "application/javascript")
ASSET_HANDLER(route_js_handler,     route_js_gz,     "application/javascript")
ASSET_HANDLER(dashboard_js_handler, dashboard_js_gz, "application/javascript")
ASSET_HANDLER(style_css_handler,    style_css_gz,    "text/css")
ASSET_HANDLER(ide_js_handler,       ide_js_gz,       "application/javascript")
ASSET_HANDLER(favicon_handler,      favicon_ico_gz,  "image/x-icon")
ASSET_HANDLER(wasm_handler,         ai_sim_wasm_gz,  "application/wasm")
#ifdef ESP_ENGINE_BOARD_IO
ASSET_HANDLER(ai_js_handler,   ai_js_gz,       "application/javascript")
#endif

// GET /api/status -> JSON device/Wi-Fi status
static esp_err_t status_handler(httpd_req_t *req)
{
    char ssid[WIFI_SSID_MAXLEN + 1];
    // Only the SSID is exposed here; pass NULL for the passphrase so this handler
    // never reads it into memory (v1.6.1 hardening, defence in depth).
    wifi_manager_get_credentials(ssid, sizeof(ssid), NULL, 0);

    char ssid_esc[WIFI_SSID_MAXLEN * 2 + 1];
    json_escape(ssid, ssid_esc, sizeof(ssid_esc));

    char ip[16];
    wifi_manager_get_ip(ip, sizeof(ip));

    esp_chip_info_t ci;
    esp_chip_info(&ci);

    long long uptime_s = esp_timer_get_time() / 1000000LL;

    char buf[384];
    int n = snprintf(buf, sizeof(buf),
        "{\"connected\":%s,"
        "\"ssid\":\"%s\","
        "\"ip\":\"%s\","
        "\"free_heap\":%u,"
        "\"uptime_s\":%lld,"
        "\"cores\":%d,"
        "\"model\":\"" CONFIG_IDF_TARGET "\"}",   // compile-time target, matches /api/meta "chip"
        wifi_manager_is_connected() ? "true" : "false",
        ssid_esc, ip,
        (unsigned)esp_get_free_heap_size(),
        uptime_s, ci.cores);

    httpd_resp_set_type(req, "application/json");
    nosniff(req);   // same-origin only now -> no Access-Control-Allow-Origin
    return httpd_resp_send(req, buf, n);
}

esp_err_t web_server_start(void)
{
    if (s_server != NULL) {
        return ESP_OK;
    }
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.lru_purge_enable = true;
    // The browser opens several connections at once on load (html, css, app.js,
    // dashboard.js, favicon, /api/meta, /api/program) plus the persistent /ws.
    // The default of 7 sockets gets exhausted and a pending asset request is
    // reset -- which left the dashboard blank. Give the server real headroom
    // (needs CONFIG_LWIP_MAX_SOCKETS >= this + 3; raised to 16 in sdkconfig).
    config.max_open_sockets = 12;
    config.max_uri_handlers = 32;      // root + assets + status + api + ws + peers/slotval + peersubs/peerwrite + edit
    config.stack_size = 10240;         // handlers build JSON with cJSON and compile scripts
    // Bound a stuck send (slow/half-dead WS client) so it cannot block the
    // single httpd task for the default 10 s and freeze the whole server.
    config.send_wait_timeout = 4;      // seconds
    // Reclaim a /ws client slot the instant httpd closes its socket -- for ANY
    // reason (browser navigated away / FIN, send error, LRU purge, shutdown).
    // Without this a stale /ws fd lingered in the client table and, once the
    // slots filled, a second browser never got a live-stream slot (live values
    // loaded but never updated). The hook closes the socket itself.
    config.close_fn = web_api_on_sock_close;
    // Keep the httpd task with the rest of the network stack (PRO_CPU / core 0 on
    // a dual-core part, where Wi-Fi + lwIP already live), leaving the real-time
    // scan a core to itself.
    config.core_id = CORE_NET;

    esp_err_t err = httpd_start(&s_server, &config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed: %s", esp_err_to_name(err));
        return err;
    }

    static const httpd_uri_t root = {
        .uri = "/", .method = HTTP_GET, .handler = root_handler };
    static const httpd_uri_t status = {
        .uri = "/api/status", .method = HTTP_GET, .handler = status_handler };
    static const httpd_uri_t appjs = {
        .uri = "/app.js", .method = HTTP_GET, .handler = app_js_handler };
    static const httpd_uri_t routejs = {
        .uri = "/route.js", .method = HTTP_GET, .handler = route_js_handler };
    static const httpd_uri_t dashjs = {
        .uri = "/dashboard.js", .method = HTTP_GET, .handler = dashboard_js_handler };
    static const httpd_uri_t css = {
        .uri = "/style.css", .method = HTTP_GET, .handler = style_css_handler };

    httpd_register_uri_handler(s_server, &root);
    httpd_register_uri_handler(s_server, &status);
    httpd_register_uri_handler(s_server, &appjs);
    httpd_register_uri_handler(s_server, &routejs);
    httpd_register_uri_handler(s_server, &dashjs);
    httpd_register_uri_handler(s_server, &css);
    static const httpd_uri_t ide = {
        .uri = "/ide.js", .method = HTTP_GET, .handler = ide_js_handler };
    static const httpd_uri_t wasm = {
        .uri = "/ai_sim.wasm", .method = HTTP_GET, .handler = wasm_handler };
    httpd_register_uri_handler(s_server, &ide);
    httpd_register_uri_handler(s_server, &wasm);
    static const httpd_uri_t favicon = {
        .uri = "/favicon.ico", .method = HTTP_GET, .handler = favicon_handler };
    httpd_register_uri_handler(s_server, &favicon);
#ifdef ESP_ENGINE_BOARD_IO
    static const httpd_uri_t aijs = {
        .uri = "/ai.js", .method = HTTP_GET, .handler = ai_js_handler };
    httpd_register_uri_handler(s_server, &aijs);
#endif
    web_api_register(s_server);

    ESP_LOGI(TAG, "HTTP server started on port %d", config.server_port);
    return ESP_OK;
}

void web_server_stop(void)
{
    if (s_server != NULL) {
        httpd_stop(s_server);
        s_server = NULL;
    }
}
