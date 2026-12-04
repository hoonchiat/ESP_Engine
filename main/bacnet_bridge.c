// bacnet_bridge.c - BACnet/IP server on the existing Wi-Fi + engine publish.
#include "bacnet_bridge.h"
#include "objects.h"

#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_netif.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"
#include "lwip/sockets.h"

#include "bacnet_apdu.h"
#include "bacnet_npdu.h"
#include "bacnet_bvlc.h"
#include "bacnet_objects.h"
#include "app_cores.h"   // CORE_NET task affinity (no-op on single-core)

static const char *TAG = "bacnet";
#define RX_BUF 1500

// desired config
static char     s_name[32] = "ESP_Engine";
static uint32_t s_instance = 100;
static uint16_t s_port     = 47808;
static uint16_t s_vendor   = 0;
static bool     s_enabled  = false;
static volatile bool s_restart;

// runtime
static bacnet_device_info_t s_dev;
static bacnet_runtime_t     s_rt;
static char                 s_dm_pw[33];   // device-mgmt password (DCC/RD); "" = none
static const bacnet_object_io_t *s_io;

#define DM_NVS_NS  "bacnet"
#define DM_NVS_KEY "dmpw"
static int       s_sock = -1;
static uint32_t  s_bcast;                 // network order
static volatile bool s_started, s_rx_stop, s_rx_running;

// ---------------------------------------------------------------------------
// netif helpers
// ---------------------------------------------------------------------------
static bool get_ip(esp_netif_ip_info_t *ip) {
    esp_netif_t *n = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (!n || esp_netif_get_ip_info(n, ip) != ESP_OK) return false;
    return ip->ip.addr != 0;
}
static void refresh_bcast(void) {
    esp_netif_ip_info_t ip;
    if (get_ip(&ip)) s_bcast = ip.ip.addr | ~ip.netmask.addr;
}

// ---------------------------------------------------------------------------
// UDP + dispatch (adapted from ESP32_BacnetIP bacnet_ip.c)
// ---------------------------------------------------------------------------
static void send_to(uint32_t ip_net, uint16_t port, const uint8_t *buf, size_t n) {
    struct sockaddr_in to = {0};
    to.sin_family = AF_INET; to.sin_addr.s_addr = ip_net; to.sin_port = htons(port);
    sendto(s_sock, buf, n, 0, (struct sockaddr *)&to, sizeof(to));
}
static void broadcast_iam(void) {
    refresh_bcast();
    uint8_t apdu[32];
    int an = bacnet_apdu_encode_iam(&s_dev, apdu, sizeof apdu);
    if (an <= 0) return;
    uint8_t npdu[48];
    int nn = npdu_encode(npdu, sizeof npdu, false, NULL, apdu, (uint16_t)an);
    if (nn <= 0) return;
    uint8_t out[64];
    int on = bvlc_encode_npdu(out, sizeof out, BVLC_ORIGINAL_BROADCAST, npdu, (uint16_t)nn);
    if (on > 0) send_to(s_bcast, s_port, out, (size_t)on);
}
static void handle_npdu(const uint8_t *npdu, uint16_t npdu_len, uint32_t from_ip, uint16_t from_port) {
    npdu_decoded_t nd;
    if (npdu_decode(npdu, npdu_len, &nd) != 0) return;
    if (nd.network_message || !nd.apdu) return;
    static uint8_t apdu[1476];
    int an = bacnet_apdu_process(nd.apdu, nd.apdu_len, &s_dev, s_io, &s_rt, apdu, sizeof apdu);
    if (an <= 0) return;
    bool bcast = ((apdu[0] >> 4) == BACNET_PDU_UNCONFIRMED_REQUEST);
    static uint8_t npv[1500];
    int nn = npdu_encode(npv, sizeof npv, false, NULL, apdu, (uint16_t)an);
    if (nn <= 0) return;
    static uint8_t out[1520];
    int on = bvlc_encode_npdu(out, sizeof out,
                 bcast ? BVLC_ORIGINAL_BROADCAST : BVLC_ORIGINAL_UNICAST, npv, (uint16_t)nn);
    if (on <= 0) return;
    if (bcast) send_to(s_bcast, s_port, out, (size_t)on);
    else       send_to(from_ip, from_port, out, (size_t)on);
}
static void tick_dcc(void) {
    if (s_rt.comms_state != BACNET_COMMS_ENABLED && s_rt.comms_timer_s > 0) {
        if (--s_rt.comms_timer_s == 0) s_rt.comms_state = BACNET_COMMS_ENABLED;
    }
}
static void rx_task(void *arg) {
    (void)arg;
    s_rx_running = true;
    broadcast_iam();
    int64_t last = esp_timer_get_time();
    uint8_t rx[RX_BUF];
    while (!s_rx_stop) {
        struct sockaddr_in from; socklen_t fl = sizeof(from);
        int n = recvfrom(s_sock, rx, sizeof(rx), 0, (struct sockaddr *)&from, &fl);
        if (n >= BVLC_HEADER_LEN) {
            bvlc_decoded_t bv;
            if (bvlc_decode(rx, (size_t)n, &bv) == 0) {
                if ((bv.function == BVLC_ORIGINAL_UNICAST || bv.function == BVLC_ORIGINAL_BROADCAST ||
                     bv.function == BVLC_FORWARDED_NPDU) && bv.npdu)
                    handle_npdu(bv.npdu, bv.npdu_len, from.sin_addr.s_addr, ntohs(from.sin_port));
                if (s_rt.reinit_request) { vTaskDelay(pdMS_TO_TICKS(50)); esp_restart(); }
            }
        }
        int64_t now = esp_timer_get_time();
        if (now - last >= 1000000) { last = now; tick_dcc(); }
    }
    s_rx_running = false;
    vTaskDelete(NULL);
}

// ---------------------------------------------------------------------------
// transport lifecycle (manager task only)
// ---------------------------------------------------------------------------
static void start_transport(void) {
    refresh_bcast();
    s_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s_sock < 0) { ESP_LOGE(TAG, "socket() failed"); return; }
    int yes = 1;
    setsockopt(s_sock, SOL_SOCKET, SO_BROADCAST, &yes, sizeof(yes));
    setsockopt(s_sock, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    struct timeval to = { .tv_sec = 1, .tv_usec = 0 };
    setsockopt(s_sock, SOL_SOCKET, SO_RCVTIMEO, &to, sizeof(to));
    struct sockaddr_in ba = {0};
    ba.sin_family = AF_INET; ba.sin_addr.s_addr = htonl(INADDR_ANY); ba.sin_port = htons(s_port);
    if (bind(s_sock, (struct sockaddr *)&ba, sizeof(ba)) < 0) {
        ESP_LOGE(TAG, "bind(:%u) failed", s_port);
        close(s_sock); s_sock = -1; return;
    }
    s_rx_stop = false;
    if (xTaskCreatePinnedToCore(rx_task, "bacnet_rx", 4096, NULL, 6, NULL, CORE_NET) != pdPASS) {
        close(s_sock); s_sock = -1; return;
    }
    s_started = true;
    ESP_LOGI(TAG, "BACnet/IP up: device=%lu port=%u vendor=%u name=%s",
             (unsigned long)s_instance, s_port, s_vendor, s_name);
}
static void stop_transport(void) {
    if (s_rx_running) { s_rx_stop = true; while (s_rx_running) vTaskDelay(pdMS_TO_TICKS(20)); }
    if (s_sock >= 0) { close(s_sock); s_sock = -1; }
    s_started = false;
    ESP_LOGI(TAG, "BACnet/IP stopped");
}
static void mgr_task(void *arg) {
    (void)arg;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(300));
        if (s_restart) { s_restart = false; if (s_started) stop_transport(); }
        esp_netif_ip_info_t ip;
        if (s_enabled && !s_started && get_ip(&ip)) start_transport();
        if (!s_enabled && s_started) stop_transport();
    }
}

// ---------------------------------------------------------------------------
// public API
// ---------------------------------------------------------------------------
void bacnet_bridge_init(void) {
    bacnet_objects_init();
    s_io = bacnet_objects_io();
    s_dev.device_instance = s_instance;
    s_dev.device_name     = s_name;
    s_dev.vendor_id       = s_vendor;
    s_dev.max_apdu        = 1476;
    s_dev.segmentation    = BACNET_SEGMENTATION_NONE;
    s_dev.clock_set       = NULL;
    s_dev.clock_get       = NULL;

    // Device-management password (DCC / ReinitializeDevice). Empty = not set.
    s_dm_pw[0] = '\0';
    nvs_handle_t h;
    if (nvs_open(DM_NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        size_t l = sizeof s_dm_pw;
        if (nvs_get_str(h, DM_NVS_KEY, s_dm_pw, &l) != ESP_OK) s_dm_pw[0] = '\0';
        nvs_close(h);
    }
    s_rt.dm_password = s_dm_pw;

    // BACnet rx + mgr belong to the network stack -> network core (no-op on C6).
    xTaskCreatePinnedToCore(mgr_task, "bacnet_mgr", 4096, NULL, 5, NULL, CORE_NET);
}

esp_err_t bacnet_bridge_set_dm_password(const char *pw) {
    nvs_handle_t h;
    esp_err_t e = nvs_open(DM_NVS_NS, NVS_READWRITE, &h);
    if (e != ESP_OK) return e;
    e = nvs_set_str(h, DM_NVS_KEY, pw ? pw : "");
    if (e == ESP_OK) e = nvs_commit(h);
    nvs_close(h);
    if (e == ESP_OK) strlcpy(s_dm_pw, pw ? pw : "", sizeof s_dm_pw);
    return e;   // s_rt.dm_password still points at s_dm_pw
}

bool bacnet_bridge_has_dm_password(void) { return s_dm_pw[0] != '\0'; }

void bacnet_bridge_apply(const char *name, uint32_t instance,
                         uint16_t port, uint16_t vendor, bool enabled) {
    if (!name) name = "ESP_Engine";
    if (port == 0) port = 47808;
    bool changed = strcmp(name, s_name) != 0 || instance != s_instance ||
                   port != s_port || vendor != s_vendor || enabled != s_enabled;
    strlcpy(s_name, name, sizeof(s_name));
    s_instance = instance; s_port = port; s_vendor = vendor; s_enabled = enabled;
    s_dev.device_instance = instance; s_dev.device_name = s_name; s_dev.vendor_id = vendor;
    if (changed) s_restart = true;    // manager converges
}

void bacnet_bridge_apply_from_program(program_t *p) {
    int ti = obj_type_index("BACnetServer");
    if (ti >= 0 && p) {
        const obj_type_t *t = obj_type(ti);
        int si = slot_index(t, "instance"), sp = slot_index(t, "port");
        int sv = slot_index(t, "vendor"),   se = slot_index(t, "enabled");
        for (uint16_t i = 0; i < p->obj_count; i++) {
            if (p->objs[i].type != ti) continue;
            obj_inst_t *o = &p->objs[i];
            bacnet_bridge_apply(o->name,
                                (uint32_t)(si >= 0 ? o->slots[si].v.f : 100),
                                (uint16_t)(sp >= 0 ? o->slots[sp].v.f : 47808),
                                (uint16_t)(sv >= 0 ? o->slots[sv].v.f : 0),
                                se >= 0 ? o->slots[se].v.b : true);
            return;
        }
    }
    bacnet_bridge_apply(s_name, s_instance, s_port, s_vendor, false);  // none -> stop
}

static void pub(uint16_t type, int inst, float v) {
    if (inst < 0 || inst > 7) return;
    bacnet_objects_sim_set(type, (uint32_t)inst, v);
}
void bacnet_pub_ai(int i, float v) { pub(BACNET_OBJ_ANALOG_INPUT,  i, v); }
void bacnet_pub_av(int i, float v) { pub(BACNET_OBJ_ANALOG_VALUE,  i, v); }
void bacnet_pub_bi(int i, bool b)  { pub(BACNET_OBJ_BINARY_INPUT,  i, b ? 1.0f : 0.0f); }
void bacnet_pub_bo(int i, bool b)  { pub(BACNET_OBJ_BINARY_OUTPUT, i, b ? 1.0f : 0.0f); }
void bacnet_pub_bv(int i, bool b)  { pub(BACNET_OBJ_BINARY_VALUE,  i, b ? 1.0f : 0.0f); }
void bacnet_pub_ao(int i, float v) { if (i >= 0 && i <= 1) bacnet_objects_sim_set(BACNET_OBJ_ANALOG_OUTPUT, (uint32_t)i, v); }

bool bacnet_read_av(int i, float *v) { return (i >= 0 && i <= 7) && bacnet_objects_effective(BACNET_OBJ_ANALOG_VALUE, (uint32_t)i, v); }
bool bacnet_read_bv(int i, float *v) { return (i >= 0 && i <= 7) && bacnet_objects_effective(BACNET_OBJ_BINARY_VALUE, (uint32_t)i, v); }

// ---- commandable-point bridge (priority array) ----------------------------
static bool pt_map(bac_pt_t pt, uint16_t *type, int inst) {
    int maxinst;
    switch (pt) {
    case BAC_PT_AV: *type = BACNET_OBJ_ANALOG_VALUE;  maxinst = 7; break;
    case BAC_PT_BV: *type = BACNET_OBJ_BINARY_VALUE;  maxinst = 7; break;
    case BAC_PT_BO: *type = BACNET_OBJ_BINARY_OUTPUT; maxinst = 7; break;
    case BAC_PT_AO: *type = BACNET_OBJ_ANALOG_OUTPUT; maxinst = 1; break;
    default: return false;
    }
    return inst >= 0 && inst <= maxinst;
}
void bacnet_cmd(bac_pt_t pt, int inst, int prio, float value, bool relinquish) {
    uint16_t t;
    if (!pt_map(pt, &t, inst) || prio < 1 || prio > 16) return;
    bacnet_objects_command(t, (uint32_t)inst, (uint8_t)prio, value, relinquish);
}
void bacnet_relinquish_default(bac_pt_t pt, int inst, float value) {
    uint16_t t;
    if (pt_map(pt, &t, inst)) bacnet_objects_sim_set(t, (uint32_t)inst, value);
}
bool bacnet_effective_pt(bac_pt_t pt, int inst, float *v) {
    uint16_t t;
    return pt_map(pt, &t, inst) && bacnet_objects_effective(t, (uint32_t)inst, v);
}
int bacnet_active_priority(bac_pt_t pt, int inst) {
    uint16_t t; int p = 0;
    if (pt_map(pt, &t, inst)) bacnet_objects_active_priority(t, (uint32_t)inst, &p);
    return p;
}

bool bacnet_bridge_running(void) { return s_started; }

void bacnet_bridge_status(char *ip, size_t iplen, uint16_t *port,
                          uint32_t *instance, int *objects, const char **name) {
    if (ip && iplen) {
        esp_netif_ip_info_t ii;
        if (get_ip(&ii)) snprintf(ip, iplen, IPSTR, IP2STR(&ii.ip));
        else             strlcpy(ip, "0.0.0.0", iplen);
    }
    if (port)     *port = s_port;
    if (instance) *instance = s_instance;
    if (objects)  *objects = s_io ? (int)s_io->count() : 0;
    if (name)     *name = s_name;
}
