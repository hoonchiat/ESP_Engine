// net_client_smoke.c - exercises the Winsock esp_http_client + esp_websocket_client
// shims against a running web_engine (default 127.0.0.1:8080). Proves the peer-net
// transports end to end, independent of net_remote's SSRF gate (which blocks a
// loopback peer). Usage: net_client_smoke [host:port]
#include <stdio.h>
#include <string.h>
#include <windows.h>
#include "esp_http_client.h"
#include "esp_websocket_client.h"

static char g_body[8192]; static int g_bodylen;
static esp_err_t http_cb(esp_http_client_event_handle_t e) {
    if (e->event_id == HTTP_EVENT_ON_DATA && e->data_len > 0) {
        int n = e->data_len;
        if (n > (int)sizeof g_body - 1 - g_bodylen) n = (int)sizeof g_body - 1 - g_bodylen;
        if (n > 0) { memcpy(g_body + g_bodylen, e->data, n); g_bodylen += n; g_body[g_bodylen] = 0; }
    }
    return ESP_OK;
}

static volatile int ws_conn = 0, ws_frames = 0;
static char ws_sample[200];
static void ws_cb(void *arg, esp_event_base_t base, int32_t ev, void *data) {
    (void)arg; (void)base;
    if (ev == WEBSOCKET_EVENT_CONNECTED) ws_conn = 1;
    else if (ev == WEBSOCKET_EVENT_DATA) {
        esp_websocket_event_data_t *d = (esp_websocket_event_data_t *)data;
        if (d && (d->op_code == 0x01 || d->op_code == 0x00) && d->data_len > 0) {
            ws_frames++;
            if (ws_frames == 1) {
                int n = d->data_len > 199 ? 199 : d->data_len;
                memcpy(ws_sample, d->data_ptr, n); ws_sample[n] = 0;
            }
        }
    }
}

int main(int argc, char **argv) {
    const char *base = argc > 1 ? argv[1] : "127.0.0.1:8080";
    char url[160];

    // 1) HTTP GET /api/meta
    g_bodylen = 0;
    snprintf(url, sizeof url, "http://%s/api/meta", base);
    esp_http_client_config_t gcfg = { .url = url, .timeout_ms = 2000, .event_handler = http_cb };
    esp_http_client_handle_t gc = esp_http_client_init(&gcfg);
    esp_err_t ge = esp_http_client_perform(gc);
    printf("GET  /api/meta  perform=%d status=%d bodylen=%d head=%.50s\n",
           ge, esp_http_client_get_status_code(gc), g_bodylen, g_body);
    esp_http_client_cleanup(gc);

    // 2) HTTP POST /api/slot  (set Ramp(id2).max=77 in the current test program)
    g_bodylen = 0;
    snprintf(url, sizeof url, "http://%s/api/slot", base);
    esp_http_client_config_t pcfg = { .url = url, .method = HTTP_METHOD_POST,
                                      .timeout_ms = 2000, .event_handler = http_cb };
    esp_http_client_handle_t pc = esp_http_client_init(&pcfg);
    esp_http_client_set_header(pc, "Content-Type", "application/json");
    const char *body = "{\"id\":2,\"slot\":\"max\",\"value\":77}";
    esp_http_client_set_post_field(pc, body, (int)strlen(body));
    esp_err_t pe = esp_http_client_perform(pc);
    printf("POST /api/slot  perform=%d status=%d resp=%.60s\n",
           pe, esp_http_client_get_status_code(pc), g_body);
    esp_http_client_cleanup(pc);

    // 3) WebSocket client: subscribe to /ws and collect a few live frames.
    snprintf(url, sizeof url, "ws://%s/ws", base);
    esp_websocket_client_config_t wcfg = { .uri = url, .reconnect_timeout_ms = 2000,
                                           .network_timeout_ms = 2000 };
    esp_websocket_client_handle_t w = esp_websocket_client_init(&wcfg);
    esp_websocket_register_events(w, WEBSOCKET_EVENT_ANY, ws_cb, NULL);
    esp_websocket_client_start(w);
    Sleep(2500);
    printf("WS   /ws        connected=%d frames=%d sample=%.110s\n", ws_conn, ws_frames, ws_sample);
    esp_websocket_client_stop(w);
    esp_websocket_client_destroy(w);
    return 0;
}
