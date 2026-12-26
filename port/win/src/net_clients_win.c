// net_clients_win.c - Winsock implementations behind the peer-net client shims:
//   * esp_http_client     - a small blocking HTTP/1.1 client (GET/POST, one request
//                           per perform, Connection: close). Delivers the response
//                           body to the config's event_handler via HTTP_EVENT_ON_DATA.
//   * esp_websocket_client - a WebSocket client: a background thread connects, does
//                           the RFC6455 client handshake, reassembles each text
//                           message and delivers it as one WEBSOCKET_EVENT_DATA, and
//                           auto-reconnects. Used by net_remote.c to subscribe to a
//                           peer's /ws live stream.
//   * mdns_query_ptr       - stub (no auto-discovery on Windows; manual peers only).
//   * esp_ip4addr_ntoa     - dotted-quad formatter.
//
// Includes winsock directly (not lwip/sockets.h), so the close()/setsockopt() macros
// there don't shadow the real Winsock calls here.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <process.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdint.h>

#include "esp_http_client.h"
#include "esp_websocket_client.h"
#include "esp_netif.h"
#include "mdns.h"

// --------------------------------------------------------------------------
// shared helpers
// --------------------------------------------------------------------------
static void wsa_ensure(void) {
    static volatile long done = 0;
    if (InterlockedCompareExchange(&done, 1, 0) == 0) {
        WSADATA w; WSAStartup(MAKEWORD(2, 2), &w);
    }
}

char *esp_ip4addr_ntoa(const esp_ip4_addr_t *addr, char *dst, uint8_t size) {
    uint32_t a = addr ? addr->addr : 0;   // network byte order: low byte = first octet
    snprintf(dst, size, "%u.%u.%u.%u",
             (unsigned)(a & 0xff), (unsigned)((a >> 8) & 0xff),
             (unsigned)((a >> 16) & 0xff), (unsigned)((a >> 24) & 0xff));
    return dst;
}

// Parse "scheme://host[:port]/path". Defaults: port 80, path "/".
static bool parse_url(const char *url, char *host, size_t hostlen, int *port, char *path, size_t pathlen) {
    if (!url) return false;
    const char *p = strstr(url, "://");
    p = p ? p + 3 : url;
    size_t i = 0;
    while (*p && *p != ':' && *p != '/' && i + 1 < hostlen) host[i++] = *p++;
    host[i] = '\0';
    while (*p && *p != ':' && *p != '/') p++;   // (host overflowed) skip remainder
    *port = 80;
    if (*p == ':') {
        p++;
        *port = atoi(p);
        while (*p && *p != '/') p++;
    }
    if (*p == '/') { snprintf(path, pathlen, "%s", p); }
    else           { snprintf(path, pathlen, "/"); }
    return host[0] != '\0';
}

// Non-blocking connect with a timeout. Returns a connected blocking socket, or
// INVALID_SOCKET. Sets SO_RCVTIMEO/SO_SNDTIMEO to rwto_ms on success.
static SOCKET tcp_connect(const char *host, int port, int conn_ms, int rwto_ms) {
    wsa_ensure();
    struct addrinfo hints, *ai = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET; hints.ai_socktype = SOCK_STREAM; hints.ai_protocol = IPPROTO_TCP;
    char portstr[8]; snprintf(portstr, sizeof portstr, "%d", port);
    if (getaddrinfo(host, portstr, &hints, &ai) != 0 || !ai) return INVALID_SOCKET;

    SOCKET s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    if (s == INVALID_SOCKET) { freeaddrinfo(ai); return INVALID_SOCKET; }

    u_long nb = 1; ioctlsocket(s, FIONBIO, &nb);
    int rc = connect(s, ai->ai_addr, (int)ai->ai_addrlen);
    bool ok = (rc == 0);
    if (rc == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK) {
        fd_set wf, ef; FD_ZERO(&wf); FD_ZERO(&ef); FD_SET(s, &wf); FD_SET(s, &ef);
        struct timeval tv = { conn_ms / 1000, (conn_ms % 1000) * 1000 };
        if (select(0, NULL, &wf, &ef, &tv) > 0 && FD_ISSET(s, &wf)) {
            int err = 0; int el = sizeof err;
            if (getsockopt(s, SOL_SOCKET, SO_ERROR, (char *)&err, &el) == 0 && err == 0) ok = true;
        }
    }
    freeaddrinfo(ai);
    if (!ok) { closesocket(s); return INVALID_SOCKET; }

    nb = 0; ioctlsocket(s, FIONBIO, &nb);   // back to blocking
    DWORD t = (DWORD)rwto_ms;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&t, sizeof t);
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char *)&t, sizeof t);
    return s;
}

static bool send_all(SOCKET s, const char *buf, int len) {
    int off = 0;
    while (off < len) {
        int n = send(s, buf + off, len - off, 0);
        if (n <= 0) return false;
        off += n;
    }
    return true;
}

static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static void base64(const uint8_t *in, int n, char *out) {
    int i = 0, o = 0;
    while (i < n) {
        uint32_t x = in[i++] << 16;
        x |= (i < n ? in[i++] : 0) << 8;
        x |= (i < n ? in[i++] : 0);
        out[o++] = B64[(x >> 18) & 0x3f];
        out[o++] = B64[(x >> 12) & 0x3f];
        out[o++] = (i > n + 1) ? '=' : B64[(x >> 6) & 0x3f];
        out[o++] = (i > n)     ? '=' : B64[x & 0x3f];
    }
    out[o] = '\0';
}

// ==========================================================================
// esp_http_client
// ==========================================================================
typedef struct { char key[48]; char val[192]; } hdr_t;
struct esp_http_client {
    char url[256];
    esp_http_client_method_t method;
    int  timeout_ms;
    http_event_handle_cb cb;
    void *user_data;
    hdr_t hdr[8]; int nhdr;
    const char *post; int post_len;
    int status;
};

esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *cfg) {
    if (!cfg) return NULL;
    struct esp_http_client *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    if (cfg->url) snprintf(c->url, sizeof c->url, "%s", cfg->url);
    c->method = cfg->method;
    c->timeout_ms = cfg->timeout_ms > 0 ? cfg->timeout_ms : 5000;
    c->cb = cfg->event_handler;
    c->user_data = cfg->user_data;
    return c;
}

esp_err_t esp_http_client_set_url(esp_http_client_handle_t c, const char *url) {
    if (!c || !url) return ESP_FAIL;
    snprintf(c->url, sizeof c->url, "%s", url);
    return ESP_OK;
}
esp_err_t esp_http_client_set_method(esp_http_client_handle_t c, esp_http_client_method_t m) {
    if (!c) return ESP_FAIL;
    c->method = m;
    return ESP_OK;
}
esp_err_t esp_http_client_set_header(esp_http_client_handle_t c, const char *key, const char *value) {
    if (!c || !key) return ESP_FAIL;
    for (int i = 0; i < c->nhdr; i++) if (strcmp(c->hdr[i].key, key) == 0) {
        snprintf(c->hdr[i].val, sizeof c->hdr[i].val, "%s", value ? value : "");
        return ESP_OK;
    }
    if (c->nhdr < (int)(sizeof c->hdr / sizeof c->hdr[0])) {
        snprintf(c->hdr[c->nhdr].key, sizeof c->hdr[0].key, "%s", key);
        snprintf(c->hdr[c->nhdr].val, sizeof c->hdr[0].val, "%s", value ? value : "");
        c->nhdr++;
    }
    return ESP_OK;
}
esp_err_t esp_http_client_set_post_field(esp_http_client_handle_t c, const char *data, int len) {
    if (!c) return ESP_FAIL;
    c->post = data; c->post_len = len;
    return ESP_OK;
}
int esp_http_client_get_status_code(esp_http_client_handle_t c) { return c ? c->status : 0; }

esp_err_t esp_http_client_perform(esp_http_client_handle_t c) {
    if (!c) return ESP_FAIL;
    c->status = 0;
    char host[128], path[192]; int port;
    if (!parse_url(c->url, host, sizeof host, &port, path, sizeof path)) return ESP_FAIL;

    SOCKET s = tcp_connect(host, port, c->timeout_ms, c->timeout_ms);
    if (s == INVALID_SOCKET) return ESP_FAIL;

    // Build request.
    char req[2048]; size_t rl = 0;
    #define ADD(...) do { int k = snprintf(req + rl, sizeof req - rl, __VA_ARGS__); \
                          if (k < 0 || (size_t)k >= sizeof req - rl) { closesocket(s); return ESP_FAIL; } rl += (size_t)k; } while (0)
    int blen = (c->post && c->post_len > 0) ? c->post_len : 0;
    ADD("%s %s HTTP/1.1\r\nHost: %s\r\n", c->method == HTTP_METHOD_POST ? "POST" : c->method == HTTP_METHOD_PUT ? "PUT" :
                                          c->method == HTTP_METHOD_DELETE ? "DELETE" : "GET", path, host);
    for (int i = 0; i < c->nhdr; i++) ADD("%s: %s\r\n", c->hdr[i].key, c->hdr[i].val);
    if (c->method == HTTP_METHOD_POST || blen > 0) ADD("Content-Length: %d\r\n", blen);
    ADD("Connection: close\r\n\r\n");
    #undef ADD

    bool sent = send_all(s, req, (int)rl) && (blen == 0 || send_all(s, c->post, blen));
    if (!sent) { closesocket(s); return ESP_FAIL; }

    // Read the whole response (Connection: close) into a growable buffer, capped so a
    // malicious/spoofed peer cannot stream an endless body and exhaust memory. 2 MB is
    // well above any legitimate peer response (a full 128-object /api/program is < ~300 KB).
    #define HTTP_RESP_MAX (2 * 1024 * 1024)
    char *resp = NULL; int cap = 0, len = 0;
    ULONGLONG until = GetTickCount64() + (ULONGLONG)c->timeout_ms * 2;   // a peer may not trickle for ever
    char tmp[2048];
    for (;;) {
        int n = recv(s, tmp, sizeof tmp, 0);
        if (n <= 0 || GetTickCount64() > until) break;   // closed, or timeout -> stop
        if ((size_t)len + (size_t)n > HTTP_RESP_MAX) { free(resp); resp = NULL; break; }  // runaway peer
        if (len + n + 1 > cap) {
            int ncap = (cap ? cap * 2 : 4096);
            while (ncap < len + n + 1) ncap *= 2;
            char *nb = realloc(resp, ncap);
            if (!nb) break;
            resp = nb; cap = ncap;
        }
        memcpy(resp + len, tmp, n); len += n; resp[len] = '\0';
    }
    closesocket(s);
    if (!resp || len < 12) { free(resp); return ESP_FAIL; }

    // Status line: "HTTP/1.1 200 OK"
    int code = 0;
    const char *sp = strchr(resp, ' ');
    if (sp) code = atoi(sp + 1);
    c->status = code;

    // Body starts after the header terminator.
    char *body = strstr(resp, "\r\n\r\n");
    int bodylen = 0;
    if (body) { body += 4; bodylen = len - (int)(body - resp); }

    if (body && bodylen > 0 && c->cb) {
        esp_http_client_event_t ev;
        memset(&ev, 0, sizeof ev);
        ev.event_id = HTTP_EVENT_ON_DATA;
        ev.client = c;
        ev.data = body;
        ev.data_len = bodylen;
        ev.user_data = c->user_data;
        c->cb(&ev);
    }
    free(resp);
    c->post = NULL; c->post_len = 0;      // the caller's buffer: not kept beyond this request
    return (code > 0) ? ESP_OK : ESP_FAIL;
}

esp_err_t esp_http_client_cleanup(esp_http_client_handle_t c) {
    free(c);
    return ESP_OK;
}

// ==========================================================================
// esp_websocket_client
// ==========================================================================
#define WS_MSG_MAX (256 * 1024)

struct esp_websocket_client {
    char uri[160];
    int  reconnect_ms, network_ms;
    esp_websocket_event_handler_t cb; void *arg;
    volatile LONG stop;
    HANDLE thread;
    volatile SOCKET sock;
};

static void ws_fire(struct esp_websocket_client *w, int32_t ev, esp_websocket_event_data_t *d) {
    if (w->cb) w->cb(w->arg, "WEBSOCKET_EVENTS", ev, d);
}

// Read exactly n bytes; returns false on error/close (and when stop is set).
static bool ws_recv_n(struct esp_websocket_client *w, uint8_t *buf, int n) {
    int off = 0;
    while (off < n) {
        if (w->stop) return false;
        int r = recv(w->sock, (char *)buf + off, n - off, 0);
        if (r > 0) { off += r; continue; }
        if (r == 0) return false;                       // peer closed
        int e = WSAGetLastError();
        if (e == WSAETIMEDOUT || e == WSAEWOULDBLOCK) continue;   // poll again (lets stop break in)
        return false;
    }
    return true;
}

// Send a masked client frame (FIN set). Used for pong/close (small payloads).
static bool ws_send_frame(struct esp_websocket_client *w, uint8_t opcode, const uint8_t *pl, int len) {
    uint8_t h[14]; int i = 0;
    h[i++] = 0x80 | (opcode & 0x0f);
    if (len < 126) h[i++] = 0x80 | (uint8_t)len;
    else { h[i++] = 0x80 | 126; h[i++] = (uint8_t)(len >> 8); h[i++] = (uint8_t)(len & 0xff); }
    uint8_t mask[4];
    for (int k = 0; k < 4; k++) { mask[k] = (uint8_t)(rand() & 0xff); h[i + k] = mask[k]; }
    i += 4;
    if (!send_all(w->sock, (char *)h, i)) return false;
    if (len > 0) {
        uint8_t stackbuf[160]; uint8_t *mp = (len <= (int)sizeof stackbuf) ? stackbuf : malloc(len);
        if (!mp) return false;
        for (int k = 0; k < len; k++) mp[k] = pl[k] ^ mask[k & 3];
        bool ok = send_all(w->sock, (char *)mp, len);
        if (mp != stackbuf) free(mp);
        return ok;
    }
    return true;
}

// One connect+serve cycle. Returns when the link drops or stop is set.
static void ws_serve_once(struct esp_websocket_client *w) {
    char host[128], path[160]; int port;
    if (!parse_url(w->uri, host, sizeof host, &port, path, sizeof path)) return;

    int conn_ms = w->network_ms > 0 ? w->network_ms : 3000;
    SOCKET s = tcp_connect(host, port, conn_ms, 500 /*recv poll*/);
    if (s == INVALID_SOCKET) return;
    w->sock = s;

    // Client handshake (no Origin -> the peer treats us as a non-browser client).
    uint8_t rnd[16]; for (int i = 0; i < 16; i++) rnd[i] = (uint8_t)(rand() & 0xff);
    char key[32]; base64(rnd, 16, key);
    char hs[320];
    int hl = snprintf(hs, sizeof hs,
        "GET %s HTTP/1.1\r\nHost: %s:%d\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
        "Sec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\n\r\n", path, host, port, key);
    if (!send_all(s, hs, hl)) { closesocket(s); w->sock = INVALID_SOCKET; return; }

    // Read the handshake response headers (up to the blank line).
    char rb[1024]; int rl = 0;
    while (rl < (int)sizeof rb - 1) {
        if (w->stop) { closesocket(s); w->sock = INVALID_SOCKET; return; }
        int n = recv(s, rb + rl, (int)sizeof rb - 1 - rl, 0);
        if (n > 0) { rl += n; rb[rl] = '\0'; if (strstr(rb, "\r\n\r\n")) break; continue; }
        if (n == 0) { closesocket(s); w->sock = INVALID_SOCKET; return; }
        int e = WSAGetLastError();
        if (e == WSAETIMEDOUT || e == WSAEWOULDBLOCK) continue;
        closesocket(s); w->sock = INVALID_SOCKET; return;
    }
    if (!strstr(rb, " 101")) { closesocket(s); w->sock = INVALID_SOCKET; return; }

    ws_fire(w, WEBSOCKET_EVENT_CONNECTED, NULL);

    // Message reassembly across fragmented (continuation) frames.
    uint8_t *msg = NULL; int msg_len = 0, msg_cap = 0, msg_op = 0;
    for (;;) {
        uint8_t h2[2];
        if (!ws_recv_n(w, h2, 2)) break;
        int op = h2[0] & 0x0f, fin = h2[0] & 0x80, masked = h2[1] & 0x80;
        uint64_t plen = h2[1] & 0x7f;
        if (plen == 126) { uint8_t e2[2]; if (!ws_recv_n(w, e2, 2)) break; plen = ((uint64_t)e2[0] << 8) | e2[1]; }
        else if (plen == 127) { uint8_t e8[8]; if (!ws_recv_n(w, e8, 8)) break;
            plen = 0; for (int k = 0; k < 8; k++) plen = (plen << 8) | e8[k]; }
        uint8_t mk[4] = {0,0,0,0};
        if (masked) { if (!ws_recv_n(w, mk, 4)) break; }

        uint8_t *pl = NULL;
        if (plen > 0) {
            if (plen > WS_MSG_MAX) break;   // runaway frame
            pl = malloc((size_t)plen);
            if (!pl) break;
            if (!ws_recv_n(w, pl, (int)plen)) { free(pl); break; }
            if (masked) for (uint64_t k = 0; k < plen; k++) pl[k] ^= mk[k & 3];
        }

        if (op == 0x9) {            // ping -> pong (control payload is <=125 per RFC 6455)
            ws_send_frame(w, 0x0A, pl, plen > 125 ? 125 : (int)plen); free(pl); continue;
        } else if (op == 0x0A) {    // pong
            free(pl); continue;
        } else if (op == 0x8) {     // close
            ws_send_frame(w, 0x08, pl, plen > 125 ? 0 : (int)plen); free(pl); break;
        }
        // text(0x1) / binary(0x2) / continuation(0x0): accumulate
        if (op != 0x0) msg_op = op;
        if (msg_len + (int)plen + 1 > msg_cap) {
            int nc = msg_cap ? msg_cap : 2048;
            while (nc < msg_len + (int)plen + 1) nc *= 2;
            if (nc > WS_MSG_MAX + 1) { free(pl); msg_len = 0; continue; }
            uint8_t *nb = realloc(msg, nc);
            if (!nb) { free(pl); msg_len = 0; continue; }
            msg = nb; msg_cap = nc;
        }
        if (plen > 0) { memcpy(msg + msg_len, pl, (size_t)plen); msg_len += (int)plen; }
        free(pl);
        if (fin) {
            msg[msg_len] = '\0';
            esp_websocket_event_data_t d;
            memset(&d, 0, sizeof d);
            d.data_ptr = (const char *)msg;
            d.data_len = msg_len;
            d.op_code = msg_op ? msg_op : 0x01;
            d.payload_len = msg_len;
            d.payload_offset = 0;
            d.fin = true;
            ws_fire(w, WEBSOCKET_EVENT_DATA, &d);
            msg_len = 0;
        }
    }
    free(msg);
    closesocket(w->sock);
    w->sock = INVALID_SOCKET;
    ws_fire(w, WEBSOCKET_EVENT_DISCONNECTED, NULL);
}

static unsigned __stdcall ws_thread(void *arg) {
    struct esp_websocket_client *w = (struct esp_websocket_client *)arg;
    while (!w->stop) {
        ws_serve_once(w);
        if (w->stop) break;
        int rc = w->reconnect_ms > 0 ? w->reconnect_ms : 2000;   // backoff, but stay responsive to stop
        for (int t = 0; t < rc && !w->stop; t += 100) Sleep(100);
    }
    return 0;
}

esp_websocket_client_handle_t esp_websocket_client_init(const esp_websocket_client_config_t *cfg) {
    if (!cfg) return NULL;
    struct esp_websocket_client *w = calloc(1, sizeof *w);
    if (!w) return NULL;
    if (cfg->uri) snprintf(w->uri, sizeof w->uri, "%s", cfg->uri);
    w->reconnect_ms = cfg->reconnect_timeout_ms;
    w->network_ms = cfg->network_timeout_ms;
    w->sock = INVALID_SOCKET;
    wsa_ensure();
    return w;
}

esp_err_t esp_websocket_register_events(esp_websocket_client_handle_t w, int32_t event,
                                        esp_websocket_event_handler_t cb, void *arg) {
    (void)event;   // this shim always delivers every event type
    if (!w) return ESP_FAIL;
    w->cb = cb; w->arg = arg;
    return ESP_OK;
}

esp_err_t esp_websocket_client_start(esp_websocket_client_handle_t w) {
    if (!w) return ESP_FAIL;
    w->stop = 0;
    w->thread = (HANDLE)_beginthreadex(NULL, 0, ws_thread, w, 0, NULL);
    return w->thread ? ESP_OK : ESP_FAIL;
}

esp_err_t esp_websocket_client_stop(esp_websocket_client_handle_t w) {
    if (!w) return ESP_FAIL;
    InterlockedExchange(&w->stop, 1);
    SOCKET s = w->sock;
    if (s != INVALID_SOCKET) { shutdown(s, SD_BOTH); closesocket(s); w->sock = INVALID_SOCKET; }
    if (w->thread) { WaitForSingleObject(w->thread, 4000); CloseHandle(w->thread); w->thread = NULL; }
    return ESP_OK;
}

esp_err_t esp_websocket_client_destroy(esp_websocket_client_handle_t w) {
    if (!w) return ESP_FAIL;
    if (w->thread) esp_websocket_client_stop(w);
    free(w);
    return ESP_OK;
}

// ==========================================================================
// mdns (stub - no auto-discovery; manual peers only)
// ==========================================================================
esp_err_t mdns_query_ptr(const char *service_type, const char *proto, uint32_t timeout,
                         size_t max_results, mdns_result_t **results) {
    (void)service_type; (void)proto; (void)timeout; (void)max_results;
    if (results) *results = NULL;
    return ESP_OK;
}
void mdns_query_results_free(mdns_result_t *results) { (void)results; }
