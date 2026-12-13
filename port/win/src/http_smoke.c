// http_smoke.c - validates the esp_http_server shim (httpd_win.c) end to end:
// serves a page, upgrades /ws, and pushes a counter to every ws client through
// httpd_queue_work -> httpd_ws_send_frame_async (the exact path the engine uses).
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>

#include "esp_http_server.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static httpd_handle_t s_srv;
#define NFD 8
static int s_fd[NFD];

static const char PAGE[] =
    "<!doctype html><meta charset=utf-8><title>httpd smoke</title>"
    "<h1>ESP_Engine httpd shim smoke</h1><pre id=o>connecting...</pre>"
    "<script>"
    "var o=document.getElementById('o');"
    "var ws=new WebSocket('ws://'+location.host+'/ws');"
    "ws.onopen=function(){o.textContent='ws open\\n';};"
    "ws.onmessage=function(e){o.textContent+=e.data+'\\n';};"
    "ws.onclose=function(){o.textContent+='ws closed\\n';};"
    "</script>";

static esp_err_t root_h(httpd_req_t *r) {
    httpd_resp_set_type(r, "text/html");
    return httpd_resp_send(r, PAGE, HTTPD_RESP_USE_STRLEN);
}
static esp_err_t ws_h(httpd_req_t *r) {
    if (r->method == HTTP_GET) {
        int fd = httpd_req_to_sockfd(r);
        for (int i=0;i<NFD;i++) if (!s_fd[i]) { s_fd[i]=fd; break; }
        printf("ws client connected fd=%d\n", fd);
        return ESP_OK;
    }
    httpd_ws_frame_t f = { .type = HTTPD_WS_TYPE_TEXT };
    httpd_ws_recv_frame(r, &f, 0);
    if (f.type == HTTPD_WS_TYPE_CLOSE) {
        int fd = httpd_req_to_sockfd(r);
        for (int i=0;i<NFD;i++) if (s_fd[i]==fd) s_fd[i]=0;
    }
    return ESP_OK;
}

typedef struct { int fd; char *data; } msg_t;
static void send_cb(void *a) {
    msg_t *m = a;
    httpd_ws_frame_t f = { .type=HTTPD_WS_TYPE_TEXT, .payload=(uint8_t*)m->data, .len=strlen(m->data) };
    if (httpd_ws_send_frame_async(s_srv, m->fd, &f) != ESP_OK)
        for (int i=0;i<NFD;i++) if (s_fd[i]==m->fd) s_fd[i]=0;
    free(m->data); free(m);
}
static void push_task(void *a) {
    (void)a; int n=0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(300));
        char buf[64]; snprintf(buf,sizeof buf,"tick %d", ++n);
        for (int i=0;i<NFD;i++) if (s_fd[i]) {
            msg_t *m=malloc(sizeof *m); if (!m) continue;
            m->fd=s_fd[i]; m->data=strdup(buf);
            if (!m->data || httpd_queue_work(s_srv,send_cb,m)!=ESP_OK) { free(m->data); free(m); }
        }
    }
}

int main(void) {
    g_httpd_default_port = 8099;
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.max_uri_handlers = 8;
    if (httpd_start(&s_srv,&cfg)!=ESP_OK) { printf("httpd_start failed\n"); return 1; }
    httpd_uri_t root = { .uri="/", .method=HTTP_GET, .handler=root_h };
    httpd_uri_t ws   = { .uri="/ws", .method=HTTP_GET, .handler=ws_h, .is_websocket=true };
    httpd_register_uri_handler(s_srv,&root);
    httpd_register_uri_handler(s_srv,&ws);
    xTaskCreate(push_task,"push",4096,NULL,5,NULL);
    printf("httpd smoke on http://127.0.0.1:8099 (Ctrl+C to quit)\n");
    fflush(stdout);
    for (;;) vTaskDelay(pdMS_TO_TICKS(1000));
    return 0;
}
