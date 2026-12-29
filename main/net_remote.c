// net_remote.c - cross-device data sharing (v1.6, WebSocket-subscribe transport).
//
// Reads (RemoteInput) ride a PERSISTENT WebSocket client to each peer's /ws live
// stream instead of a per-second HTTP poll: one socket per peer, values pushed
// ~4 Hz, matched to local targets by (remId, slot-index). This removes the
// fresh-TCP-connection-per-poll churn that pinned the peer's httpd socket pool in
// TIME_WAIT and made the online flag flap. Writes (RemoteOutput) use a reused
// keep-alive HTTP handle, sent on change plus a slow idempotent refresh. A slow
// keep-alive HTTP GET is the fallback for a target whose slot never appears in
// the stream (a peer *config* slot, which /ws omits) or while the WS link is down.
//
// Threading: the engine calls net_remote_apply_from_program() under its lock and
// we only touch tables there (no network I/O) and raise s_peers_dirty. The
// CORE_NET task reconciles the per-peer WS/HTTP clients, drives writes, and runs
// the read fallback. Each peer's WS event runs on that client's own task and
// writes cached values under s_lock. Reads/writes from the scan use the two eval
// hooks, which only take s_lock briefly.
#include "net_remote.h"
#include "objects.h"     // obj_type_index
#include "app_cores.h"   // CORE_NET

#include <string.h>
#include <math.h>
#include <stdlib.h>
#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_http_client.h"
#include "esp_websocket_client.h"
#include "esp_netif.h"
#include "mdns.h"
#include "nvs.h"
#include "cJSON.h"

#include "auth_store.h"   // shared cluster token presented on device-to-device writes

static const char *TAG = "net_remote";

#define MAX_RT     32     // RemoteInput read targets
#define MAX_WT     32     // RemoteOutput write targets
#define MAX_MANUAL 16     // saved manual peers
#define MAX_PEERS  8      // distinct peer units (one WS + one keep-alive HTTP each)
#define MAX_SUB    48     // dashboard peer-subscriptions (mirrored onto this unit's /ws)
#define HTTP_TMO   800    // per-request timeout (ms), writes + read fallback

// The online window must COVER the fallback cadence, or a read that lives only on
// the HTTP fallback (a config slot the peer's /ws never streams, or while the WS
// link is reconnecting) flaps: it would go online on each fallback GET, then expire
// before the next one. So: fallback refreshes every 4 s, online holds for 7 s (one
// missed fallback of slack), and a WS reconnect gap (2 s) is well inside the window.
#define ONLINE_TMO_US      7000000  // read is "online" if a frame/fallback for it arrived < 7 s ago
#define FALLBACK_AFTER_US  2500000  // start the HTTP fallback if WS hasn't delivered in 2.5 s
#define FALLBACK_PER_US    4000000  // fallback GET cadence per target (< ONLINE_TMO_US)
#define WRITE_REFRESH_US  15000000  // idempotent re-send of an unchanged write (survives peer reboot)

#define WS_RX_BUF   2048            // esp_websocket_client receive chunk; big frames arrive in pieces
#define WS_ACC_MAX  32768           // hard cap on a reassembled live frame
#define WS_URI_LEN  48

#define NR_NS      "peers"
#define NR_KEY     "manual"

// RemoteInput/RemoteOutput config-slot layout (must match sd_remotein/sd_remoteout
// in objects.c): ip1,ip2,ip3,ip4, remId, remIdx, periodMs are slots 0..6.
#define SL_IP0 0
#define SL_REMID 4
#define SL_REMIDX 5
#define SL_PERIOD 6

typedef struct {
    uint16_t id; uint8_t ip[4]; int remId; int remIdx; uint32_t periodMs;
    float value; int64_t last_seen_us; int64_t fallback_next_us;
} rtarget_t;

typedef struct {
    uint16_t id; uint8_t ip[4]; int remId; int remIdx; uint32_t periodMs;
    float desired; bool enable; float last_sent; bool have_last; bool online; int64_t next_us;
    bool refused;   // reachable but the peer rejected the write (e.g. target slot is link-driven)
} wtarget_t;

typedef struct { char ip[16]; char name[24]; } manual_t;

// A dashboard peer-subscription: a peer slot the dashboard wants, which this unit
// fetches over its per-peer WS and re-emits on its OWN /ws (as an id:-2 element) so
// the browser reads it same-origin instead of polling the peer cross-origin.
typedef struct { uint8_t ip[4]; int id; int idx; float value; bool have; int64_t last_seen_us; } sub_t;

typedef struct { char *buf; int cap; int len; } httpbuf_t;

// One per distinct peer IP referenced by a RemoteInput/RemoteOutput. The WS client
// is started only when the peer has read targets; the keep-alive HTTP handle serves
// writes and the read fallback. acc[] is the WS reassembly buffer, touched only by
// this peer's WS event task. hb/hbbuf capture a fallback-GET response body (the
// task serializes HTTP per peer, so one buffer is safe).
typedef struct {
    bool used;
    uint8_t ip[4];
    bool has_reads, has_writes;
    esp_websocket_client_handle_t ws;
    volatile bool connected;
    char *acc; int acc_len, acc_cap;
    esp_http_client_handle_t http;
    httpbuf_t hb; char hbbuf[192];
} peer_t;

static SemaphoreHandle_t s_lock;                 // guards the tables below
static rtarget_t s_rt[MAX_RT];  static int s_rt_n;
static wtarget_t s_wt[MAX_WT];  static int s_wt_n;
static manual_t  s_manual[MAX_MANUAL]; static int s_manual_n;
static sub_t     s_sub[MAX_SUB]; static int s_sub_n;   // dashboard peer-subscriptions
static peer_t    s_peers[MAX_PEERS];             // owned by the CORE_NET task
static int s_ti_remin = -1, s_ti_remout = -1;    // cached type indices
static int s_ti_reminb = -1, s_ti_remoutb = -1;  // binary variants (same config layout)
static volatile bool s_peers_dirty = false;      // apply asks the task to reconcile peers
static uint32_t s_last_own_ip = 0;               // re-reconcile when our IP appears/changes (boot/DHCP)
static uint32_t own_ip(void);                     // (defined below) current STA IPv4, 0 if none

// SSRF containment (v1.7): only permit outbound peer connections to an IPv4 on the
// device's OWN subnet. Reject loopback / multicast / reserved / link-local, and the
// subnet network & broadcast addresses. Fails closed when we have no IP yet (nothing
// is reachable then anyway); the net task re-reconciles once an address arrives.
static bool ip_allowed(const uint8_t ip[4]) {
    if (ip[0] == 0 || ip[0] == 127 || ip[0] >= 224) return false;   // 0/8, loopback, mcast/reserved
    if (ip[0] == 169 && ip[1] == 254) return false;                 // link-local
    esp_netif_t *nif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t info;
    if (!nif || esp_netif_get_ip_info(nif, &info) != ESP_OK || info.ip.addr == 0) return false;
    // Compare per-octet so byte order never matters: lwip stores .addr in network
    // order (byte[0] = first octet on this little-endian target), and ip[] is the
    // dotted quad in the same octet order.
    uint8_t own[4], msk[4];
    memcpy(own, &info.ip.addr, 4);
    memcpy(msk, &info.netmask.addr, 4);
    bool is_net = true, is_bcast = true;
    for (int i = 0; i < 4; i++) {
        if ((ip[i] & msk[i]) != (own[i] & msk[i])) return false;    // outside our subnet
        uint8_t host = ip[i] & (uint8_t)~msk[i];
        if (host != 0)               is_net   = false;
        if (host != (uint8_t)~msk[i]) is_bcast = false;
    }
    if (is_net || is_bcast) return false;                           // subnet network / broadcast
    return true;
}

// --------------------------------------------------------------------------
// Manual-peer NVS store
// --------------------------------------------------------------------------
static void manual_load(void) {
    s_manual_n = 0;
    nvs_handle_t h;
    if (nvs_open(NR_NS, NVS_READONLY, &h) != ESP_OK) return;
    size_t len = 0;
    if (nvs_get_str(h, NR_KEY, NULL, &len) == ESP_OK && len > 0 && len < 4096) {
        char *buf = malloc(len);
        if (buf && nvs_get_str(h, NR_KEY, buf, &len) == ESP_OK) {
            cJSON *arr = cJSON_Parse(buf);
            if (cJSON_IsArray(arr)) {
                cJSON *it;
                cJSON_ArrayForEach(it, arr) {
                    if (s_manual_n >= MAX_MANUAL) break;
                    const char *ip = cJSON_GetStringValue(cJSON_GetObjectItem(it, "ip"));
                    const char *nm = cJSON_GetStringValue(cJSON_GetObjectItem(it, "name"));
                    if (!ip) continue;
                    snprintf(s_manual[s_manual_n].ip, sizeof s_manual[0].ip, "%s", ip);
                    snprintf(s_manual[s_manual_n].name, sizeof s_manual[0].name, "%s", nm ? nm : ip);
                    s_manual_n++;
                }
            }
            cJSON_Delete(arr);
        }
        free(buf);
    }
    nvs_close(h);
}

static void manual_save(void) {
    cJSON *arr = cJSON_CreateArray();
    for (int i = 0; i < s_manual_n; i++) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "ip", s_manual[i].ip);
        cJSON_AddStringToObject(o, "name", s_manual[i].name);
        cJSON_AddItemToArray(arr, o);
    }
    char *s = cJSON_PrintUnformatted(arr);
    cJSON_Delete(arr);
    if (!s) return;
    nvs_handle_t h;
    if (nvs_open(NR_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_str(h, NR_KEY, s);
        nvs_commit(h);
        nvs_close(h);
    }
    free(s);
}

// Validate a dotted-quad string (4 octets 0-255, no trailing junk) before we
// store it. Rejects malformed input like "999.1.1.1" or "1.2.3.4x" at the door
// rather than persisting junk that pollutes the picker and the NVS list.
static bool valid_ipv4(const char *s) {
    int a, b, c, d; char extra;
    if (!s || sscanf(s, "%d.%d.%d.%d%c", &a, &b, &c, &d, &extra) != 4) return false;
    return !((a | b | c | d) & ~0xff);
}

esp_err_t net_remote_manual_add(const char *ip, const char *name) {
    if (!valid_ipv4(ip)) return ESP_ERR_INVALID_ARG;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int found = -1;
    for (int i = 0; i < s_manual_n; i++) if (strcmp(s_manual[i].ip, ip) == 0) { found = i; break; }
    if (found < 0) {
        if (s_manual_n >= MAX_MANUAL) { xSemaphoreGive(s_lock); return ESP_ERR_NO_MEM; }
        found = s_manual_n++;
    }
    snprintf(s_manual[found].ip, sizeof s_manual[0].ip, "%s", ip);
    snprintf(s_manual[found].name, sizeof s_manual[0].name, "%s", (name && name[0]) ? name : ip);
    manual_save();
    xSemaphoreGive(s_lock);
    return ESP_OK;
}

esp_err_t net_remote_manual_del(const char *ip) {
    if (!ip) return ESP_ERR_INVALID_ARG;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (int i = 0; i < s_manual_n; i++) {
        if (strcmp(s_manual[i].ip, ip) == 0) {
            for (int j = i + 1; j < s_manual_n; j++) s_manual[j - 1] = s_manual[j];
            s_manual_n--;
            manual_save();
            break;
        }
    }
    xSemaphoreGive(s_lock);
    return ESP_OK;
}

// --------------------------------------------------------------------------
// Peer WS live-stream subscription (reads)
// --------------------------------------------------------------------------
// Parse one complete /ws live frame from a peer and fan its values into any
// RemoteInput targets bound to that peer. The frame is a JSON array of
// {"id":<obj>,"slot":"<name>","i":<slotIdx>,"v":<num|bool>} (plus a scan_us meta
// element with id:-1). We match by (id, i) == (remId, remIdx); slot names are
// ignored here (the index is exact and avoids needing the peer's type table).
static void ws_parse_frame(peer_t *p, const char *json) {
    cJSON *arr = cJSON_Parse(json);
    if (!cJSON_IsArray(arr)) { cJSON_Delete(arr); return; }
    int64_t now = esp_timer_get_time();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    cJSON *it;
    cJSON_ArrayForEach(it, arr) {
        cJSON *jid = cJSON_GetObjectItem(it, "id");
        cJSON *ji  = cJSON_GetObjectItem(it, "i");
        cJSON *jv  = cJSON_GetObjectItem(it, "v");
        if (!cJSON_IsNumber(jid) || !cJSON_IsNumber(ji)) continue;
        int id = jid->valueint, idx = ji->valueint;
        float v;
        if (cJSON_IsBool(jv))        v = cJSON_IsTrue(jv) ? 1.0f : 0.0f;
        else if (cJSON_IsNumber(jv)) v = (float)jv->valuedouble;
        else continue;
        if (!isfinite(v)) continue;
        for (int k = 0; k < s_rt_n; k++) {
            rtarget_t *t = &s_rt[k];
            if (t->remId == id && t->remIdx == idx && memcmp(t->ip, p->ip, 4) == 0) {
                t->value = v; t->last_seen_us = now;
            }
        }
        for (int k = 0; k < s_sub_n; k++) {
            sub_t *su = &s_sub[k];
            if (su->id == id && su->idx == idx && memcmp(su->ip, p->ip, 4) == 0) {
                su->value = v; su->have = true; su->last_seen_us = now;
            }
        }
    }
    xSemaphoreGive(s_lock);
    cJSON_Delete(arr);
}

static void ws_event(void *arg, esp_event_base_t base, int32_t ev, void *data) {
    (void)base;
    peer_t *p = (peer_t *)arg;
    esp_websocket_event_data_t *d = (esp_websocket_event_data_t *)data;
    switch (ev) {
    case WEBSOCKET_EVENT_CONNECTED:
        p->connected = true; p->acc_len = 0;
        ESP_LOGI(TAG, "ws connected %u.%u.%u.%u", p->ip[0], p->ip[1], p->ip[2], p->ip[3]);
        break;
    case WEBSOCKET_EVENT_DISCONNECTED:
    case WEBSOCKET_EVENT_ERROR:
    case WEBSOCKET_EVENT_CLOSED:
        p->connected = false; p->acc_len = 0;
        break;
    case WEBSOCKET_EVENT_DATA: {
        if (!d) break;
        // Text (0x01) or its continuation chunks (0x00). A large live frame is
        // delivered in WS_RX_BUF-sized pieces with payload_offset/payload_len set.
        // Ignore ping/pong/close/binary.
        if (d->op_code != 0x01 && d->op_code != 0x00) break;
        if (d->payload_len <= 0 || d->data_len < 0) break;
        int total = d->payload_len;
        if (total > WS_ACC_MAX - 1) { p->acc_len = 0; break; }   // runaway frame: drop (also guards total+1)
        if (total + 1 > p->acc_cap) {
            char *nb = realloc(p->acc, total + 1);
            if (!nb) { p->acc_len = 0; break; }
            p->acc = nb; p->acc_cap = total + 1;
        }
        if (d->payload_offset == 0) p->acc_len = 0;
        if (d->payload_offset == p->acc_len &&
            d->payload_offset + d->data_len <= p->acc_cap - 1) {
            memcpy(p->acc + d->payload_offset, d->data_ptr, d->data_len);
            p->acc_len = d->payload_offset + d->data_len;
        } else {
            p->acc_len = 0; break;   // out-of-order / overflow: resync on the next frame
        }
        if (p->acc_len >= total) {               // frame complete
            p->acc[p->acc_len] = '\0';
            ws_parse_frame(p, p->acc);
            p->acc_len = 0;
        }
        break;
    }
    default: break;
    }
}

// --------------------------------------------------------------------------
// Peer keep-alive HTTP (writes + read fallback), reused across requests
// --------------------------------------------------------------------------
static esp_err_t http_evt(esp_http_client_event_handle_t e) {
    if (e->event_id == HTTP_EVENT_ON_DATA && e->user_data && e->data_len > 0) {
        httpbuf_t *b = (httpbuf_t *)e->user_data;
        int n = e->data_len;
        if (n > b->cap - 1 - b->len) n = b->cap - 1 - b->len;
        if (n > 0) { memcpy(b->buf + b->len, e->data, n); b->len += n; b->buf[b->len] = '\0'; }
    }
    return ESP_OK;
}

static esp_http_client_handle_t peer_http(peer_t *p) {
    if (p->http) return p->http;
    char url[32];
    snprintf(url, sizeof url, "http://%u.%u.%u.%u/", p->ip[0], p->ip[1], p->ip[2], p->ip[3]);
    p->hb.buf = p->hbbuf; p->hb.cap = sizeof p->hbbuf; p->hb.len = 0;
    esp_http_client_config_t cfg = {
        .url = url, .timeout_ms = HTTP_TMO, .keep_alive_enable = true,
        .disable_auto_redirect = true,       // a peer must not send us, and the token, elsewhere
        .event_handler = http_evt, .user_data = &p->hb,
    };
    p->http = esp_http_client_init(&cfg);
    return p->http;
}

// Attach the shared cluster token (if provisioned) so a peer with auth enabled
// accepts this device-to-device write. Reads (WS / slotval GET) are unauthenticated.
static void add_bearer(esp_http_client_handle_t c) {
    char tok[AUTH_TOKEN_MAXLEN + 1];
    if (auth_get(tok, sizeof tok) > 0) {
        char hdr[AUTH_TOKEN_MAXLEN + 8];
        snprintf(hdr, sizeof hdr, "Bearer %s", tok);
        esp_http_client_set_header(c, "Authorization", hdr);
    }
}

// POST http://ip/api/slot {"id":,"idx":,"value":} on the peer's keep-alive handle.
// Returns true on a 200 (written). On failure, *refused distinguishes a reachable
// peer that rejected the write (non-200 + {error}, e.g. the target slot is
// link-driven) -- whose reason is copied into errbuf -- from an unreachable peer.
static bool http_write(peer_t *p, int remId, int remIdx, float val,
                       bool *refused, char *errbuf, size_t errlen) {
    if (refused) *refused = false;
    esp_http_client_handle_t c = peer_http(p);
    if (!c) return false;
    char url[48], body[64];
    snprintf(url, sizeof url, "http://%u.%u.%u.%u/api/slot", p->ip[0], p->ip[1], p->ip[2], p->ip[3]);
    int n = snprintf(body, sizeof body, "{\"id\":%d,\"idx\":%d,\"value\":%g}", remId, remIdx, (double)val);
    p->hb.buf = p->hbbuf; p->hb.cap = sizeof p->hbbuf; p->hb.len = 0; p->hbbuf[0] = '\0';
    esp_http_client_set_url(c, url);
    esp_http_client_set_method(c, HTTP_METHOD_POST);
    esp_http_client_set_header(c, "Content-Type", "application/json");
    add_bearer(c);
    esp_http_client_set_post_field(c, body, n);
    if (esp_http_client_perform(c) != ESP_OK) return false;       // unreachable
    if (esp_http_client_get_status_code(c) == 200) return true;   // written
    if (refused) *refused = true;                                 // reachable but rejected
    if (errbuf && errlen && p->hbbuf[0]) {
        cJSON *j = cJSON_Parse(p->hbbuf);
        const char *em = j ? cJSON_GetStringValue(cJSON_GetObjectItem(j, "error")) : NULL;
        if (em) snprintf(errbuf, errlen, "%s", em);
        cJSON_Delete(j);
    }
    return false;
}

// GET http://ip/api/slotval?id=&idx= on the keep-alive handle -> *v. Fallback for
// a config slot (not in the /ws stream) or while the WS link is down.
static bool http_read(peer_t *p, int remId, int remIdx, float *v) {
    esp_http_client_handle_t c = peer_http(p);
    if (!c) return false;
    char url[96];
    snprintf(url, sizeof url, "http://%u.%u.%u.%u/api/slotval?id=%d&idx=%d",
             p->ip[0], p->ip[1], p->ip[2], p->ip[3], remId, remIdx);
    p->hb.buf = p->hbbuf; p->hb.cap = sizeof p->hbbuf; p->hb.len = 0; p->hbbuf[0] = '\0';
    esp_http_client_set_url(c, url);
    esp_http_client_set_method(c, HTTP_METHOD_GET);
    esp_http_client_set_post_field(c, NULL, 0);
    bool ok = false;
    if (esp_http_client_perform(c) == ESP_OK && esp_http_client_get_status_code(c) == 200) {
        cJSON *j = cJSON_Parse(p->hbbuf);
        if (j && cJSON_IsTrue(cJSON_GetObjectItem(j, "ok"))) {
            cJSON *jv = cJSON_GetObjectItem(j, "v");
            cJSON *jb = cJSON_GetObjectItem(j, "b");
            if (cJSON_IsNumber(jv))    { *v = (float)jv->valuedouble; ok = isfinite(*v); }
            else if (cJSON_IsBool(jb)) { *v = cJSON_IsTrue(jb) ? 1.0f : 0.0f; ok = true; }
        }
        cJSON_Delete(j);
    }
    return ok;
}

// --------------------------------------------------------------------------
// Peer lifecycle (CORE_NET task only; no engine lock held here)
// --------------------------------------------------------------------------
static peer_t *peer_find(const uint8_t ip[4]) {
    for (int i = 0; i < MAX_PEERS; i++)
        if (s_peers[i].used && memcmp(s_peers[i].ip, ip, 4) == 0) return &s_peers[i];
    return NULL;
}

static void peer_start_ws(peer_t *p) {
    char uri[WS_URI_LEN];
    snprintf(uri, sizeof uri, "ws://%u.%u.%u.%u/ws", p->ip[0], p->ip[1], p->ip[2], p->ip[3]);
    esp_websocket_client_config_t cfg = {
        .uri = uri,
        .buffer_size = WS_RX_BUF,
        .reconnect_timeout_ms = 2000,
        .network_timeout_ms = 3000,
        .task_stack = 6144,       // headroom for cJSON parse of a full live frame
        .task_prio = 4,
    };
    p->ws = esp_websocket_client_init(&cfg);
    if (!p->ws) { ESP_LOGW(TAG, "ws init failed for %u.%u.%u.%u", p->ip[0], p->ip[1], p->ip[2], p->ip[3]); return; }
    esp_websocket_register_events(p->ws, WEBSOCKET_EVENT_ANY, ws_event, p);
    if (esp_websocket_client_start(p->ws) != ESP_OK)
        ESP_LOGW(TAG, "ws start failed for %u.%u.%u.%u", p->ip[0], p->ip[1], p->ip[2], p->ip[3]);
}

static void peer_ws_stop(peer_t *p) {
    if (p->ws) { esp_websocket_client_stop(p->ws); esp_websocket_client_destroy(p->ws); p->ws = NULL; }
    p->connected = false; p->acc_len = 0;
}

static void peer_free(peer_t *p) {
    peer_ws_stop(p);
    if (p->http) { esp_http_client_cleanup(p->http); p->http = NULL; }
    free(p->acc); p->acc = NULL; p->acc_cap = 0;
    p->used = false; p->has_reads = p->has_writes = false;
}

// Rebuild the set of live peer clients to match the current read/write targets:
// start a WS client for each peer with reads, a keep-alive HTTP handle (lazily) for
// writes/fallback, and tear down peers no longer referenced.
static void peers_reconcile(void) {
    uint8_t want_ip[MAX_PEERS][4];
    bool want_rd[MAX_PEERS] = {0}, want_wr[MAX_PEERS] = {0};
    int nwant = 0;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (int k = 0; k < s_rt_n; k++) {
        int f = -1;
        for (int j = 0; j < nwant; j++) if (memcmp(want_ip[j], s_rt[k].ip, 4) == 0) { f = j; break; }
        if (f < 0 && nwant < MAX_PEERS && ip_allowed(s_rt[k].ip)) { f = nwant++; memcpy(want_ip[f], s_rt[k].ip, 4); }
        if (f >= 0) want_rd[f] = true;
    }
    for (int k = 0; k < s_wt_n; k++) {
        int f = -1;
        for (int j = 0; j < nwant; j++) if (memcmp(want_ip[j], s_wt[k].ip, 4) == 0) { f = j; break; }
        if (f < 0 && nwant < MAX_PEERS && ip_allowed(s_wt[k].ip)) { f = nwant++; memcpy(want_ip[f], s_wt[k].ip, 4); }
        if (f >= 0) want_wr[f] = true;
    }
    for (int k = 0; k < s_sub_n; k++) {   // dashboard subs also need the peer's WS stream
        int f = -1;
        for (int j = 0; j < nwant; j++) if (memcmp(want_ip[j], s_sub[k].ip, 4) == 0) { f = j; break; }
        if (f < 0 && nwant < MAX_PEERS && ip_allowed(s_sub[k].ip)) { f = nwant++; memcpy(want_ip[f], s_sub[k].ip, 4); }
        if (f >= 0) want_rd[f] = true;
    }
    xSemaphoreGive(s_lock);

    for (int i = 0; i < MAX_PEERS; i++) if (s_peers[i].used) {
        bool keep = false;
        for (int j = 0; j < nwant; j++) if (memcmp(s_peers[i].ip, want_ip[j], 4) == 0) { keep = true; break; }
        if (!keep) peer_free(&s_peers[i]);
    }
    for (int j = 0; j < nwant; j++) {
        peer_t *p = peer_find(want_ip[j]);
        if (!p) {
            for (int i = 0; i < MAX_PEERS; i++) if (!s_peers[i].used) { p = &s_peers[i]; break; }
            if (!p) { ESP_LOGW(TAG, "peer table full"); continue; }
            memset(p, 0, sizeof *p);
            p->used = true; memcpy(p->ip, want_ip[j], 4);
        }
        p->has_reads = want_rd[j]; p->has_writes = want_wr[j];
        if (p->has_reads && !p->ws)  peer_start_ws(p);   // subscribe
        if (!p->has_reads && p->ws)  peer_ws_stop(p);     // writes-only peer: no stream needed
    }
}

// --------------------------------------------------------------------------
// Background task (CORE_NET): peer reconcile, writes, read fallback
// --------------------------------------------------------------------------
static void net_remote_task(void *arg) {
    (void)arg;
    for (;;) {
        uint32_t oip = own_ip();                  // re-reconcile once our IP appears / changes,
        if (oip != s_last_own_ip) { s_last_own_ip = oip; s_peers_dirty = true; }  // so SSRF-gated peers connect post-DHCP
        if (s_peers_dirty) { s_peers_dirty = false; peers_reconcile(); }
        int64_t now = esp_timer_get_time();

        // ---- read fallback (config slots, or while a WS link is down) ----
        xSemaphoreTake(s_lock, portMAX_DELAY); int rn = s_rt_n; xSemaphoreGive(s_lock);
        for (int i = 0; i < rn; i++) {
            rtarget_t t; bool need = false;
            xSemaphoreTake(s_lock, portMAX_DELAY);
            if (i < s_rt_n) {
                t = s_rt[i];
                need = (now - s_rt[i].last_seen_us > FALLBACK_AFTER_US) && (now >= s_rt[i].fallback_next_us);
            }
            xSemaphoreGive(s_lock);
            if (!need) continue;
            peer_t *p = peer_find(t.ip);
            float v = 0; bool ok = p && http_read(p, t.remId, t.remIdx, &v);
            now = esp_timer_get_time();
            xSemaphoreTake(s_lock, portMAX_DELAY);
            for (int k = 0; k < s_rt_n; k++) if (s_rt[k].id == t.id) {
                if (ok) { s_rt[k].value = v; s_rt[k].last_seen_us = now; }
                s_rt[k].fallback_next_us = now + FALLBACK_PER_US;
                break;
            }
            xSemaphoreGive(s_lock);
        }

        // ---- writes (RemoteOutput): on change, or an idempotent slow refresh ----
        xSemaphoreTake(s_lock, portMAX_DELAY); int wn = s_wt_n; xSemaphoreGive(s_lock);
        for (int i = 0; i < wn; i++) {
            wtarget_t t; bool due = false;
            xSemaphoreTake(s_lock, portMAX_DELAY);
            if (i < s_wt_n) {
                t = s_wt[i];
                bool changed = !s_wt[i].have_last || s_wt[i].desired != s_wt[i].last_sent;
                due = s_wt[i].enable && (changed || now >= s_wt[i].next_us);
            }
            xSemaphoreGive(s_lock);
            if (!due) continue;
            peer_t *p = peer_find(t.ip);
            bool refused = false; char werr[100] = {0};
            bool ok = p && http_write(p, t.remId, t.remIdx, t.desired, &refused, werr, sizeof werr);
            now = esp_timer_get_time();
            bool log_refused = false;
            xSemaphoreTake(s_lock, portMAX_DELAY);
            for (int k = 0; k < s_wt_n; k++) if (s_wt[k].id == t.id) {
                s_wt[k].online = ok;
                log_refused = refused && !s_wt[k].refused;   // only log the false->true edge
                s_wt[k].refused = refused;
                // On success OR a policy refusal, mark "sent" so a reachable-but-rejected
                // write backs off to the 15 s refresh cadence instead of retrying every tick.
                if (ok || refused) { s_wt[k].last_sent = t.desired; s_wt[k].have_last = true; }
                s_wt[k].next_us = now + WRITE_REFRESH_US;
                break;
            }
            xSemaphoreGive(s_lock);
            if (log_refused)
                ESP_LOGW(TAG, "remote write to %u.%u.%u.%u id%d idx%d refused: %s",
                         t.ip[0], t.ip[1], t.ip[2], t.ip[3], t.remId, t.remIdx,
                         werr[0] ? werr : "(no reason)");
        }

        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

// --------------------------------------------------------------------------
// eval hooks (scan context; brief lock)
// --------------------------------------------------------------------------
void net_remote_read(uint16_t local_id, float *v, bool *online) {
    *v = 0; *online = false;
    if (!s_lock) return;
    int64_t now = esp_timer_get_time();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (int i = 0; i < s_rt_n; i++) if (s_rt[i].id == local_id) {
        *v = s_rt[i].value;
        *online = (now - s_rt[i].last_seen_us) < ONLINE_TMO_US;   // debounced: survives dropped frames
        break;
    }
    xSemaphoreGive(s_lock);
}

bool net_remote_set_write(uint16_t local_id, float v, bool enable) {
    bool online = false;
    if (!s_lock) return false;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (int i = 0; i < s_wt_n; i++) if (s_wt[i].id == local_id) {
        s_wt[i].desired = v; s_wt[i].enable = enable; online = s_wt[i].online; break;
    }
    xSemaphoreGive(s_lock);
    return online;
}

// --------------------------------------------------------------------------
// apply (snapshot targets out of a program; no network I/O)
// --------------------------------------------------------------------------
void net_remote_apply_from_program(program_t *p) {
    if (!s_lock) return;   // not inited yet
    xSemaphoreTake(s_lock, portMAX_DELAY);
    // Carry-over buffers are static (not on the stack): each is ~1.4 KB and this
    // path runs on the apply caller's stack (the main task / a 4 KB task), where
    // 2.8 KB of locals overflowed and crashed the single-core C6 on boot. Safe as
    // static because the whole body runs inside s_lock, so it's never re-entered.
    static rtarget_t old_rt[MAX_RT]; int old_rn = s_rt_n; memcpy(old_rt, s_rt, sizeof(rtarget_t) * old_rn);
    static wtarget_t old_wt[MAX_WT]; int old_wn = s_wt_n; memcpy(old_wt, s_wt, sizeof(wtarget_t) * old_wn);
    s_rt_n = 0; s_wt_n = 0;
    if (p) for (uint16_t k = 0; k < p->obj_count; k++) {
        obj_inst_t *o = &p->objs[k];
        if ((o->type == s_ti_remin || o->type == s_ti_reminb) && s_rt_n < MAX_RT) {
            rtarget_t *t = &s_rt[s_rt_n++];
            memset(t, 0, sizeof *t);
            t->id = o->id;
            for (int b = 0; b < 4; b++) t->ip[b] = (uint8_t)o->slots[SL_IP0 + b].v.f;
            t->remId  = whole(o->slots[SL_REMID].v.f);
            t->remIdx = whole(o->slots[SL_REMIDX].v.f);
            t->periodMs = whole(o->slots[SL_PERIOD].v.f) < 200 ? 200 : (uint32_t)whole(o->slots[SL_PERIOD].v.f);
            // carry over the last live value + freshness so a re-apply doesn't blip offline
            for (int j = 0; j < old_rn; j++) if (old_rt[j].id == t->id) {
                t->value = old_rt[j].value; t->last_seen_us = old_rt[j].last_seen_us; break;
            }
        } else if ((o->type == s_ti_remout || o->type == s_ti_remoutb) && s_wt_n < MAX_WT) {
            wtarget_t *t = &s_wt[s_wt_n++];
            memset(t, 0, sizeof *t);
            t->id = o->id;
            for (int b = 0; b < 4; b++) t->ip[b] = (uint8_t)o->slots[SL_IP0 + b].v.f;
            t->remId  = whole(o->slots[SL_REMID].v.f);
            t->remIdx = whole(o->slots[SL_REMIDX].v.f);
            t->periodMs = whole(o->slots[SL_PERIOD].v.f) < 200 ? 200 : (uint32_t)whole(o->slots[SL_PERIOD].v.f);
            for (int j = 0; j < old_wn; j++) if (old_wt[j].id == t->id) {
                t->desired = old_wt[j].desired; t->enable = old_wt[j].enable;
                t->last_sent = old_wt[j].last_sent; t->have_last = old_wt[j].have_last;
                t->online = old_wt[j].online; break;
            }
        }
    }
    s_peers_dirty = true;   // let the CORE_NET task (re)open/close WS + HTTP clients
    xSemaphoreGive(s_lock);
}

// --------------------------------------------------------------------------
// peer discovery (mDNS browse + manual list) -> JSON
// --------------------------------------------------------------------------
static uint32_t own_ip(void) {
    esp_netif_t *nif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t ip;
    if (nif && esp_netif_get_ip_info(nif, &ip) == ESP_OK) return ip.ip.addr;
    return 0;
}

static const char *txt_get(mdns_result_t *r, const char *key, const char *def) {
    for (size_t i = 0; i < r->txt_count; i++)
        if (r->txt[i].key && strcmp(r->txt[i].key, key) == 0 && r->txt[i].value) return r->txt[i].value;
    return def;
}

// Is this IP string already in the array (so mDNS + manual don't duplicate)?
static bool arr_has_ip(cJSON *arr, const char *ip) {
    cJSON *it;
    cJSON_ArrayForEach(it, arr) {
        const char *s = cJSON_GetStringValue(cJSON_GetObjectItem(it, "ip"));
        if (s && strcmp(s, ip) == 0) return true;
    }
    return false;
}

char *net_remote_peers_json(void) {
    cJSON *arr = cJSON_CreateArray();
    uint32_t self = own_ip();

    mdns_result_t *res = NULL;
    if (mdns_query_ptr("_espengine", "_tcp", 1500, 16, &res) == ESP_OK) {
        for (mdns_result_t *r = res; r; r = r->next) {
            for (mdns_ip_addr_t *a = r->addr; a; a = a->next) {
                if (a->addr.type != ESP_IPADDR_TYPE_V4) continue;
                if (a->addr.u_addr.ip4.addr == self) break;   // skip self
                char ipstr[16];
                esp_ip4addr_ntoa(&a->addr.u_addr.ip4, ipstr, sizeof ipstr);
                if (arr_has_ip(arr, ipstr)) break;
                cJSON *o = cJSON_CreateObject();
                cJSON_AddStringToObject(o, "ip", ipstr);
                cJSON_AddStringToObject(o, "name", txt_get(r, "name", r->hostname ? r->hostname : ipstr));
                cJSON_AddStringToObject(o, "chip", txt_get(r, "chip", ""));
                cJSON_AddStringToObject(o, "ver",  txt_get(r, "ver", ""));
                cJSON_AddStringToObject(o, "source", "mdns");
                cJSON_AddItemToArray(arr, o);
                break;   // one IPv4 per result
            }
        }
        mdns_query_results_free(res);
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (int i = 0; i < s_manual_n; i++) {
        if (arr_has_ip(arr, s_manual[i].ip)) continue;
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "ip", s_manual[i].ip);
        cJSON_AddStringToObject(o, "name", s_manual[i].name);
        cJSON_AddStringToObject(o, "chip", "");
        cJSON_AddStringToObject(o, "ver", "");
        cJSON_AddStringToObject(o, "source", "manual");
        cJSON_AddItemToArray(arr, o);
    }
    xSemaphoreGive(s_lock);

    char *s = cJSON_PrintUnformatted(arr);
    cJSON_Delete(arr);
    return s;
}

// --------------------------------------------------------------------------
// Dashboard peer-subscriptions (Phase 2): the dashboard registers the peer slots
// its widgets need; this unit subscribes (WS) and re-emits them on its own /ws so
// the browser reads them same-origin. Writes relay through this unit too.
// --------------------------------------------------------------------------
static bool parse_ip4(const char *s, uint8_t ip[4]) {
    if (!s) return false;
    int a, b, c, d; char extra;
    // %c traps trailing junk ("1.2.3.4.5" / "1.2.3.4x" -> 5 fields -> reject).
    if (sscanf(s, "%d.%d.%d.%d%c", &a, &b, &c, &d, &extra) != 4) return false;
    if ((a | b | c | d) & ~0xff) return false;   // each octet 0..255
    ip[0] = (uint8_t)a; ip[1] = (uint8_t)b; ip[2] = (uint8_t)c; ip[3] = (uint8_t)d;
    return true;
}

// Replace the whole subscription list from a POST body: {"subs":[{"ip","id","idx"}...]}
// (a bare array is also accepted). Carries last values over so widgets don't blink.
void net_remote_set_subs(const char *json) {
    if (!s_lock || !json) return;
    cJSON *root = cJSON_Parse(json);
    cJSON *arr = root ? cJSON_GetObjectItem(root, "subs") : NULL;
    if (!cJSON_IsArray(arr)) arr = cJSON_IsArray(root) ? root : NULL;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    static sub_t old[MAX_SUB]; int oldn = s_sub_n; memcpy(old, s_sub, sizeof(sub_t) * oldn);
    s_sub_n = 0;
    if (arr) {
        cJSON *it;
        cJSON_ArrayForEach(it, arr) {
            if (s_sub_n >= MAX_SUB) break;
            const char *ip = cJSON_GetStringValue(cJSON_GetObjectItem(it, "ip"));
            cJSON *jid  = cJSON_GetObjectItem(it, "id");
            cJSON *jidx = cJSON_GetObjectItem(it, "idx");
            uint8_t ipb[4];
            if (!parse_ip4(ip, ipb) || !cJSON_IsNumber(jid) || !cJSON_IsNumber(jidx)) continue;
            sub_t *su = &s_sub[s_sub_n++];
            memset(su, 0, sizeof *su);
            memcpy(su->ip, ipb, 4);
            su->id = jid->valueint; su->idx = jidx->valueint;
            for (int j = 0; j < oldn; j++)
                if (old[j].id == su->id && old[j].idx == su->idx && memcmp(old[j].ip, su->ip, 4) == 0) {
                    su->value = old[j].value; su->have = old[j].have; su->last_seen_us = old[j].last_seen_us; break;
                }
        }
    }
    s_peers_dirty = true;   // reconcile WS clients for any new/dropped peer
    xSemaphoreGive(s_lock);
    cJSON_Delete(root);
}

// Comma-prefixed /ws fragment for every subscription that has a value:
//   ,{"id":-2,"p":"a.b.c.d","ri":<id>,"ii":<idx>,"v":<num>,"on":0|1}
// Spliced into the live frame by the ws push task. Caller frees (NULL if none).
char *net_remote_subs_live_json(void) {
    if (!s_lock) return NULL;
    int64_t now = esp_timer_get_time();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_sub_n == 0) { xSemaphoreGive(s_lock); return NULL; }
    size_t cap = (size_t)s_sub_n * 96 + 8;   // worst-case entry ~91 bytes
    char *buf = malloc(cap);
    if (!buf) { xSemaphoreGive(s_lock); return NULL; }
    int len = 0;
    for (int i = 0; i < s_sub_n; i++) {
        if (!s_sub[i].have) continue;
        bool on = (now - s_sub[i].last_seen_us) < ONLINE_TMO_US;
        int n = snprintf(buf + len, cap - len,
            ",{\"id\":-2,\"p\":\"%u.%u.%u.%u\",\"ri\":%d,\"ii\":%d,\"v\":%g,\"on\":%d}",
            s_sub[i].ip[0], s_sub[i].ip[1], s_sub[i].ip[2], s_sub[i].ip[3],
            s_sub[i].id, s_sub[i].idx, (double)s_sub[i].value, on ? 1 : 0);
        if (n < 0 || (size_t)n >= cap - (size_t)len) break;
        len += n;
    }
    xSemaphoreGive(s_lock);
    if (len == 0) { free(buf); return NULL; }
    buf[len] = '\0';
    return buf;
}

// Relay a dashboard write to a peer (same-origin from the browser's view). A
// transient client -- writes are interactive, not continuous, and this avoids
// racing the CORE_NET task's per-peer keep-alive handle.
bool net_remote_relay_write(const uint8_t ip[4], int id, int idx, float v) {
    if (!ip_allowed(ip)) return false;   // SSRF containment: same-subnet peers only
    char url[48], body[64];
    snprintf(url, sizeof url, "http://%u.%u.%u.%u/api/slot", ip[0], ip[1], ip[2], ip[3]);
    int n = snprintf(body, sizeof body, "{\"id\":%d,\"idx\":%d,\"value\":%g}", id, idx, (double)v);
    esp_http_client_config_t cfg = { .url = url, .method = HTTP_METHOD_POST, .timeout_ms = HTTP_TMO,
                                     .disable_auto_redirect = true };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return false;
    esp_http_client_set_header(c, "Content-Type", "application/json");
    add_bearer(c);
    esp_http_client_set_post_field(c, body, n);
    bool ok = (esp_http_client_perform(c) == ESP_OK && esp_http_client_get_status_code(c) == 200);
    esp_http_client_cleanup(c);
    return ok;
}

// --------------------------------------------------------------------------
// init
// --------------------------------------------------------------------------
void net_remote_init(void) {
    if (s_lock) return;
    s_lock = xSemaphoreCreateMutex();
    s_ti_remin  = obj_type_index("RemoteAnalogInput");
    s_ti_remout = obj_type_index("RemoteAnalogOutput");
    s_ti_reminb = obj_type_index("RemoteBinaryInput");
    s_ti_remoutb= obj_type_index("RemoteBinaryOutput");
    manual_load();
    xTaskCreatePinnedToCore(net_remote_task, "net_remote", 4096, NULL, 4, NULL, CORE_NET);
    ESP_LOGI(TAG, "net_remote up (WS-subscribe; RemoteInput=%d/%d RemoteOutput=%d/%d, %d manual peers)",
             s_ti_remin, s_ti_reminb, s_ti_remout, s_ti_remoutb, s_manual_n);
}
