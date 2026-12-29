// main_win.c - ESP_Engine Windows soft-controller entry point.
//
// Mirrors the device app_main startup (NVS -> auth -> peer net -> web server ->
// BACnet/IP -> engine), minus the Wi-Fi radio and the UART console. The HTTP/WS
// server, the scan, the BACnet/IP server and the peer clients each run on their own
// threads; the main thread runs a small stdin console (type `help`). The web UI
// (wiresheet + dashboard) is served at http://127.0.0.1:<port>/ by default; pass
// --bind any to reach it from the LAN and to enable cross-device peer sharing.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "esp_http_server.h"   // g_httpd_default_port, g_httpd_bind_ip
#include "esp_netif.h"         // report the LAN URL when bound non-loopback
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "engine.h"
#include "web_server.h"
#include "auth_store.h"
#include "bacnet_bridge.h"
#include "net_remote.h"

// ---------------------------------------------------------------- CLI
static void usage(const char *argv0) {
    printf(
        "ESP_Engine %s - Windows soft-controller\n"
        "\n"
        "Usage: %s [options]\n"
        "  --port N        HTTP/WebSocket listen port (default 8080)\n"
        "  --bind ADDR     listen address:\n"
        "                    loopback   127.0.0.1 only (default; no firewall prompt)\n"
        "                    any|lan    all interfaces - LAN access + peer sharing\n"
        "                    <ipv4>     a specific local interface address\n"
        "  --help, -h      this help\n"
        "\n"
        "Program, dashboard, peers and auth token persist to %%LOCALAPPDATA%%\\ESP_Engine\\\n"
        "nvs.dat (the Windows stand-in for the device's NVS flash) and auto-run on the next\n"
        "launch. Type `help` at the console once running.\n",
        ESP_ENGINE_VERSION, argv0);
}

// ---------------------------------------------------------------- console REPL
static void print_console_help(void) {
    printf(
        "commands:\n"
        "  help            this list\n"
        "  ver             version string\n"
        "  stat            object count + scan period\n"
        "  prog            program JSON (objects + links)\n"
        "  live            live slot values (one snapshot)\n"
        "  exec            scan execution order\n"
        "  peers           discovered + manual peer units\n"
        "  scan [ms]       show, or set, the scan period\n"
        "  auth            is a device token set? (writes from the network then need it)\n"
        "  auth set TOKEN  set it; auth clear removes it\n"
        "  bacpw PASSWORD  let BACnet restart or silence this unit with this password; bacpw - removes it\n"
        "  quit, exit      stop the soft-controller\n");
}

static void print_json(char *(*fn)(void)) {
    char *j = fn();
    printf("%s\n", j ? j : "(null)");
    free(j);
}

// Trim leading/trailing ASCII whitespace in place; returns the trimmed start.
static char *trim(char *s) {
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    size_t n = strlen(s);
    while (n && (s[n-1]==' '||s[n-1]=='\t'||s[n-1]=='\r'||s[n-1]=='\n')) s[--n] = 0;
    return s;
}

static void console_loop(void) {
    char line[256];
    printf("esp> "); fflush(stdout);
    while (fgets(line, sizeof line, stdin)) {
        char *cmd = trim(line);
        char *arg = strpbrk(cmd, " \t");
        if (arg) { *arg++ = 0; arg = trim(arg); }

        if (!*cmd) {
            /* blank line */
        } else if (!strcmp(cmd,"help") || !strcmp(cmd,"?")) {
            print_console_help();
        } else if (!strcmp(cmd,"ver") || !strcmp(cmd,"version")) {
            printf("%s\n", ESP_ENGINE_VERSION);
        } else if (!strcmp(cmd,"stat")) {
            printf("objects=%d  scan=%u ms\n", engine_obj_count(), (unsigned)engine_get_scan_ms());
        } else if (!strcmp(cmd,"prog") || !strcmp(cmd,"dump")) {
            print_json(engine_program_json);
        } else if (!strcmp(cmd,"live")) {
            print_json(engine_live_json);
        } else if (!strcmp(cmd,"exec")) {
            print_json(engine_exec_json);
        } else if (!strcmp(cmd,"peers")) {
            print_json(net_remote_peers_json);
        } else if (!strcmp(cmd,"scan")) {
            if (arg && *arg) {
                uint32_t ms = (uint32_t)strtoul(arg, NULL, 10);
                if (engine_set_scan_ms(ms) == ESP_OK) printf("scan=%u ms\n", (unsigned)engine_get_scan_ms());
                else                                   printf("rejected (scan period out of range)\n");
            } else {
                printf("scan=%u ms\n", (unsigned)engine_get_scan_ms());
            }
        } else if (!strcmp(cmd,"auth")) {
            const char *tok = arg && !strncmp(arg, "set ", 4) ? trim(arg + 4) : NULL, *why = tok ? auth_weak_reason(tok) : NULL;
            if (why)                             printf("auth: rejected - token %s\n", why);
            else if (tok && auth_set(tok))       printf("auth: could not be saved\n");
            else if (arg && !strcmp(arg, "clear") && auth_clear()) printf("auth: could not be saved\n");
            else                                 printf("auth: %s\n", auth_enabled() ? "set" : "none");
        } else if (!strcmp(cmd,"bacpw") && arg && *arg) {
            esp_err_t e = bacnet_bridge_set_dm_password(strcmp(arg, "-") ? arg : "");
            printf("bacpw: %s\n", e ? "could not be saved" : bacnet_bridge_has_dm_password() ? "set" : "none");
        } else if (!strcmp(cmd,"quit") || !strcmp(cmd,"exit")) {
            engine_save_retained();
            printf("stopping.\n");
            return;
        } else {
            printf("unknown command '%s' (try `help`)\n", cmd);
        }
        printf("esp> "); fflush(stdout);
    }
    // stdin closed (e.g. launched with no console / input redirected): keep serving.
    printf("\n(stdin closed; serving - Ctrl+C to quit)\n"); fflush(stdout);
    for (;;) vTaskDelay(pdMS_TO_TICKS(3600000));
}

int main(int argc, char **argv) {
    uint16_t    port    = 8080;
    const char *bind_ip = NULL;   // NULL => loopback

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--port") && i + 1 < argc) {
            port = (uint16_t)atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--bind") && i + 1 < argc) {
            bind_ip = argv[++i];
        } else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h") || !strcmp(argv[i], "/?")) {
            usage(argv[0]); return 0;
        } else {
            printf("unknown option '%s' (try --help)\n", argv[i]); return 2;
        }
    }
    g_httpd_default_port = port;
    g_httpd_bind_ip      = bind_ip;

    int lan = bind_ip && bind_ip[0] &&
              (strcmp(bind_ip,"127.0.0.1") != 0) && (strcmp(bind_ip,"loopback") != 0);

    printf("ESP_Engine %s - Windows soft-controller\n", ESP_ENGINE_VERSION);

    nvs_flash_init();
    auth_store_init();      // shared bearer token (writes open until one is set)
    net_remote_init();      // peer layer (WS clients + manual-peer NVS store)

    if (web_server_start() != ESP_OK) { printf("web_server_start failed\n"); return 1; }
    bacnet_bridge_init();   // BACnet/IP server on UDP 47808 (Winsock)
    engine_init();          // load saved program (if any) and start the scan task

    if (lan) {
        esp_netif_ip_info_t ip;
        if (esp_netif_get_ip_info(esp_netif_get_handle_from_ifkey("WIFI_STA_DEF"), &ip) == ESP_OK &&
            ip.ip.addr != 0) {
            char buf[16];
            esp_ip4addr_ntoa(&ip.ip, buf, sizeof buf);
            printf("web UI:  http://%s:%u/   (LAN - bound all interfaces)\n", buf, (unsigned)port);
        } else {
            printf("web UI:  http://<this-host-ip>:%u/   (LAN - bound all interfaces)\n", (unsigned)port);
        }
        printf("note:    Windows Firewall may prompt to allow inbound connections.\n");
        if (!auth_enabled())
            printf("warning: anyone on this network can change the program; type  auth set <token>\n");
    } else {
        printf("web UI:  http://127.0.0.1:%u/   (loopback only; --bind any for LAN)\n", (unsigned)port);
    }
    fflush(stdout);

    console_loop();
    return 0;
}
