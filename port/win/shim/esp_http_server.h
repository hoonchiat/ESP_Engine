// esp_http_server.h shim - the subset of the ESP-IDF HTTP server API the sources
// use, backed by a hand-written Winsock HTTP/1.1 + WebSocket server (src/httpd_win.c).
// Hand-written (not Mongoose) to keep the product repo free of GPL code and to need
// no network download at build time.
#pragma once

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "esp_err.h"
#include "freertos/task.h"   // ESP's esp_http_server.h pulls in FreeRTOS; app_cores.h needs tskNO_AFFINITY

typedef void *httpd_handle_t;

// Subset of http_method (values match ESP-IDF / http_parser).
typedef enum {
    HTTP_DELETE  = 0,
    HTTP_GET     = 1,
    HTTP_HEAD    = 2,
    HTTP_POST    = 3,
    HTTP_PUT     = 4,
    HTTP_OPTIONS = 6,
} httpd_method_t;

#define HTTPD_RESP_USE_STRLEN (-1)

typedef struct httpd_req {
    httpd_handle_t handle;
    int            method;
    const char    *uri;
    size_t         content_len;
    void          *user_ctx;
    void          *aux;     // internal: connection + parse/response state
} httpd_req_t;

typedef struct {
    const char    *uri;
    httpd_method_t method;
    esp_err_t    (*handler)(httpd_req_t *r);
    void          *user_ctx;
    bool           is_websocket;
    bool           handle_ws_control_frames;
    const char    *supported_subprotocol;
} httpd_uri_t;

typedef void (*httpd_close_func_t)(httpd_handle_t hd, int sockfd);
typedef void (*httpd_work_fn_t)(void *arg);

typedef struct {
    uint16_t           server_port;
    uint16_t           ctrl_port;
    int                core_id;            // ignored (single scheduler)
    size_t             stack_size;         // ignored
    int                max_open_sockets;
    int                max_uri_handlers;
    int                max_resp_headers;
    int                backlog_conn;
    bool               lru_purge_enable;   // ignored (we close HTTP conns promptly)
    int                recv_wait_timeout;  // seconds (ignored; localhost)
    int                send_wait_timeout;  // seconds (ignored; localhost)
    httpd_close_func_t close_fn;
} httpd_config_t;

// Default listen port, settable by main before web_server_start (Phase 5 --port).
extern uint16_t g_httpd_default_port;

// Listen address, settable by main before web_server_start (Phase 5 --bind). NULL or
// empty means loopback (127.0.0.1) - no Windows Firewall prompt. "any"/"0.0.0.0"/"lan"
// binds all interfaces (LAN access + peer sharing); a dotted IPv4 binds that address.
extern const char *g_httpd_bind_ip;

#define HTTPD_DEFAULT_CONFIG() ((httpd_config_t){            \
        .server_port      = g_httpd_default_port,            \
        .ctrl_port        = 0,                               \
        .core_id          = 0,                               \
        .stack_size       = 8192,                            \
        .max_open_sockets = 7,                               \
        .max_uri_handlers = 8,                               \
        .max_resp_headers = 8,                               \
        .backlog_conn     = 5,                               \
        .lru_purge_enable = false,                           \
        .recv_wait_timeout = 5,                              \
        .send_wait_timeout = 5,                              \
        .close_fn         = NULL })

// ---- lifecycle ----
esp_err_t httpd_start(httpd_handle_t *handle, const httpd_config_t *config);
esp_err_t httpd_stop(httpd_handle_t handle);
esp_err_t httpd_register_uri_handler(httpd_handle_t handle, const httpd_uri_t *uri);

// ---- response ----
esp_err_t httpd_resp_send(httpd_req_t *r, const char *buf, int buf_len);   // buf_len<0 => strlen
esp_err_t httpd_resp_sendstr(httpd_req_t *r, const char *str);
esp_err_t httpd_resp_set_status(httpd_req_t *r, const char *status);       // e.g. "404 Not Found"
esp_err_t httpd_resp_set_type(httpd_req_t *r, const char *type);           // e.g. "application/json"
esp_err_t httpd_resp_set_hdr(httpd_req_t *r, const char *field, const char *value);

// ---- request ----
int       httpd_req_recv(httpd_req_t *r, char *buf, size_t buf_len);
size_t    httpd_req_get_url_query_len(httpd_req_t *r);
esp_err_t httpd_req_get_url_query_str(httpd_req_t *r, char *buf, size_t buf_len);
esp_err_t httpd_query_key_value(const char *qstr, const char *key, char *val, size_t val_size);
size_t    httpd_req_get_hdr_value_len(httpd_req_t *r, const char *field);
esp_err_t httpd_req_get_hdr_value_str(httpd_req_t *r, const char *field, char *val, size_t val_size);
int       httpd_req_to_sockfd(httpd_req_t *r);

// ---- websocket ----
typedef enum {
    HTTPD_WS_TYPE_CONTINUE = 0x0,
    HTTPD_WS_TYPE_TEXT     = 0x1,
    HTTPD_WS_TYPE_BINARY   = 0x2,
    HTTPD_WS_TYPE_CLOSE    = 0x8,
    HTTPD_WS_TYPE_PING     = 0x9,
    HTTPD_WS_TYPE_PONG     = 0xA,
} httpd_ws_type_t;

typedef struct {
    bool            final;
    bool            fragmented;
    httpd_ws_type_t type;
    uint8_t        *payload;
    size_t          len;
} httpd_ws_frame_t;

esp_err_t httpd_ws_recv_frame(httpd_req_t *r, httpd_ws_frame_t *pkt, size_t max_len);
esp_err_t httpd_ws_send_frame_async(httpd_handle_t hd, int sockfd, httpd_ws_frame_t *frame);
esp_err_t httpd_queue_work(httpd_handle_t hd, httpd_work_fn_t fn, void *arg);
esp_err_t httpd_sess_trigger_close(httpd_handle_t hd, int sockfd);
