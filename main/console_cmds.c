// console_cmds.c - wifi_* commands for the serial REPL.
#include "console_cmds.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_console.h"
#include "esp_err.h"
#include "esp_wifi.h"
#include "esp_system.h"
#include "esp_heap_caps.h"
#include "argtable3/argtable3.h"
#include "linenoise/linenoise.h"

#include "wifi_manager.h"
#include "engine.h"
#include "bacnet_bridge.h"
#include "auth_store.h"

// ---- wifi_set <ssid> [password] -------------------------------------------
static struct {
    struct arg_str *ssid;
    struct arg_str *pass;
    struct arg_end *end;
} set_args;

static int cmd_wifi_set(int argc, char **argv)
{
    int nerr = arg_parse(argc, argv, (void **)&set_args);
    if (nerr != 0) {
        arg_print_errors(stderr, set_args.end, argv[0]);
        return 1;
    }
    const char *ssid = set_args.ssid->sval[0];
    const char *pass = set_args.pass->count ? set_args.pass->sval[0] : "";

    esp_err_t err = wifi_manager_set_credentials(ssid, pass);
    if (err == ESP_OK) {
        printf("Saved SSID '%s' (%s).\n", ssid,
               pass[0] ? "with password" : "open network");
        printf("Run 'wifi_connect' to apply now (auto-connects on next boot).\n");
    } else {
        printf("Error saving credentials: %s\n", esp_err_to_name(err));
    }
    return 0;
}

// ---- config (interactive ssid / password / hostname) ----------------------
// Prompts for each field showing the present value; a blank entry keeps it.
// The stored password is never echoed back — only "(set)"/"(none)".
static int cmd_config(int argc, char **argv)
{
    (void)argc; (void)argv;
    char ssid[WIFI_SSID_MAXLEN + 1], pass[WIFI_PASS_MAXLEN + 1], host[WIFI_HOST_MAXLEN + 1];
    wifi_manager_get_credentials(ssid, sizeof(ssid), pass, sizeof(pass));
    wifi_manager_get_hostname(host, sizeof(host));

    printf("Interactive config - press Enter to keep the current value.\n");
    char prompt[96], *l;

    // SSID
    snprintf(prompt, sizeof(prompt), "SSID [%s]: ", ssid[0] ? ssid : "(none)");
    l = linenoise(prompt);
    char nssid[WIFI_SSID_MAXLEN + 1];
    strlcpy(nssid, (l && l[0]) ? l : ssid, sizeof(nssid));
    linenoiseFree(l);

    // Password (masked present value; '-' clears it)
    snprintf(prompt, sizeof(prompt), "Password [%s] (Enter=keep, '-'=clear): ",
             pass[0] ? "(set)" : "(none)");
    l = linenoise(prompt);
    char npass[WIFI_PASS_MAXLEN + 1];
    if (l && l[0] == '-' && l[1] == '\0') npass[0] = '\0';
    else strlcpy(npass, (l && l[0]) ? l : pass, sizeof(npass));
    linenoiseFree(l);

    // Hostname
    snprintf(prompt, sizeof(prompt), "Hostname [%s]: ", host[0] ? host : WIFI_HOST_DEFAULT);
    l = linenoise(prompt);
    char nhost[WIFI_HOST_MAXLEN + 1];
    strlcpy(nhost, (l && l[0]) ? l : host, sizeof(nhost));
    linenoiseFree(l);

    // BACnet device-management password (DCC / ReinitializeDevice; masked, '-' clears)
    snprintf(prompt, sizeof(prompt), "BACnet DCC/RD password [%s] (Enter=keep, '-'=clear): ",
             bacnet_bridge_has_dm_password() ? "(set)" : "(none)");
    l = linenoise(prompt);
    const char *bacpw = NULL;                  // NULL = keep current
    char bacpwbuf[33];
    if (l && l[0] == '-' && l[1] == '\0') { bacpwbuf[0] = '\0'; bacpw = bacpwbuf; }
    else if (l && l[0])                   { strlcpy(bacpwbuf, l, sizeof bacpwbuf); bacpw = bacpwbuf; }
    linenoiseFree(l);

    // Apply Wi-Fi credentials (only when changed)
    bool wifi_changed = strcmp(nssid, ssid) != 0 || strcmp(npass, pass) != 0;
    if (wifi_changed) {
        esp_err_t e = wifi_manager_set_credentials(nssid, npass);
        if (e == ESP_OK)
            printf("Wi-Fi  : saved SSID '%s' (%s)\n", nssid, npass[0] ? "secured" : "open");
        else
            printf("Wi-Fi  : error %s\n", esp_err_to_name(e));
    } else {
        printf("Wi-Fi  : unchanged\n");
    }

    // Apply hostname (only when changed)
    if (strcmp(nhost, host) != 0) {
        esp_err_t e = wifi_manager_set_hostname(nhost);
        if (e == ESP_OK) printf("Host   : %s.local\n", nhost);
        else             printf("Host   : error %s (unchanged)\n", esp_err_to_name(e));
    } else {
        printf("Host   : unchanged (%s.local)\n", host);
    }

    // Apply BACnet device-management password (only when changed)
    if (bacpw) {
        esp_err_t e = bacnet_bridge_set_dm_password(bacpw);
        if (e == ESP_OK) printf("BACnet : DCC/RD password %s\n", bacpw[0] ? "set" : "cleared");
        else             printf("BACnet : error %s\n", esp_err_to_name(e));
    } else {
        printf("BACnet : DCC/RD password unchanged\n");
    }

    if (wifi_changed) printf("Run 'wifi_connect' to apply the new Wi-Fi now.\n");
    return 0;
}

// ---- wifi_connect ----------------------------------------------------------
static int cmd_wifi_connect(int argc, char **argv)
{
    (void)argc; (void)argv;
    if (!wifi_manager_has_credentials()) {
        printf("No credentials stored. Use 'wifi_set <ssid> [password]' first.\n");
        return 0;
    }
    esp_err_t err = wifi_manager_connect();
    printf("Connecting... (%s)\n", esp_err_to_name(err));
    printf("Use 'wifi_status' to check progress.\n");
    return 0;
}

// ---- wifi_disconnect -------------------------------------------------------
static int cmd_wifi_disconnect(int argc, char **argv)
{
    (void)argc; (void)argv;
    wifi_manager_disconnect();
    printf("Disconnected.\n");
    return 0;
}

// ---- wifi_status -----------------------------------------------------------
static int cmd_wifi_status(int argc, char **argv)
{
    (void)argc; (void)argv;
    char ssid[WIFI_SSID_MAXLEN + 1];
    char pass[WIFI_PASS_MAXLEN + 1];
    wifi_manager_get_credentials(ssid, sizeof(ssid), pass, sizeof(pass));

    char ip[16];
    wifi_manager_get_ip(ip, sizeof(ip));
    char host[WIFI_HOST_MAXLEN + 1];
    wifi_manager_get_hostname(host, sizeof(host));

    printf("Stored SSID : %s\n", ssid[0] ? ssid : "(none)");
    printf("Security    : %s\n", pass[0] ? "password set" : "open / none");
    printf("Hostname    : %s.local\n", host);
    printf("Connected   : %s\n", wifi_manager_is_connected() ? "yes" : "no");
    printf("IP address  : %s\n", ip);
    return 0;
}

// ---- wifi_scan -------------------------------------------------------------
static const char *authmode_str(wifi_auth_mode_t m)
{
    switch (m) {
    case WIFI_AUTH_OPEN:            return "OPEN";
    case WIFI_AUTH_WEP:             return "WEP";
    case WIFI_AUTH_WPA_PSK:         return "WPA-PSK";
    case WIFI_AUTH_WPA2_PSK:        return "WPA2-PSK";
    case WIFI_AUTH_WPA_WPA2_PSK:    return "WPA/WPA2-PSK";
    case WIFI_AUTH_ENTERPRISE:      return "WPA2-ENT";
    case WIFI_AUTH_WPA3_PSK:        return "WPA3-PSK";
    case WIFI_AUTH_WPA2_WPA3_PSK:   return "WPA2/WPA3-PSK";
    case WIFI_AUTH_WAPI_PSK:        return "WAPI-PSK";
    case WIFI_AUTH_OWE:             return "OWE";
    case WIFI_AUTH_WPA3_ENT_192:    return "WPA3-ENT-192";
    default:                        return "?";
    }
}

static int cmd_wifi_scan(int argc, char **argv)
{
    (void)argc; (void)argv;
    wifi_scan_config_t sc = {0};   // active scan, all channels, all SSIDs
    printf("Scanning...\n");
    esp_err_t e = esp_wifi_scan_start(&sc, true);   // blocking
    if (e != ESP_OK) {
        printf("scan failed: %s\n", esp_err_to_name(e));
        return 0;
    }
    uint16_t n = 0;
    esp_wifi_scan_get_ap_num(&n);
    if (n == 0) { printf("no APs found\n"); return 0; }
    wifi_ap_record_t *recs = calloc(n, sizeof(wifi_ap_record_t));
    if (!recs) { printf("out of memory\n"); return 0; }
    esp_wifi_scan_get_ap_records(&n, recs);
    printf("%-26s ch rssi  auth            phy\n", "SSID");
    for (int i = 0; i < n; i++) {
        wifi_ap_record_t *r = &recs[i];
        printf("%-26s %2d %4d  %-15s %s%s%s%s\n",
               (char *)r->ssid, r->primary, r->rssi, authmode_str(r->authmode),
               r->phy_11b ? "b" : "", r->phy_11g ? "g" : "",
               r->phy_11n ? "n" : "", r->phy_11ax ? "/ax" : "");
    }
    free(recs);
    return 0;
}

// ---- wifi_erase ------------------------------------------------------------
static int cmd_wifi_erase(int argc, char **argv)
{
    (void)argc; (void)argv;
    wifi_manager_disconnect();
    esp_err_t err = wifi_manager_erase_credentials();
    printf(err == ESP_OK ? "Credentials erased.\n"
                         : "Error erasing: %s\n", esp_err_to_name(err));
    return 0;
}

// ---- host (non-interactive get/set hostname; used by the batch flasher) ----
// `host`        -> prints "hostname: <name>" (one parseable line)
// `host <name>` -> set the hostname (e.g. ESP32_XX), prints the result
static int cmd_host(int argc, char **argv)
{
    if (argc >= 2) {
        esp_err_t e = wifi_manager_set_hostname(argv[1]);
        if (e == ESP_OK) printf("hostname: %s\n", argv[1]);
        else             printf("host error: %s\n", esp_err_to_name(e));
        return 0;
    }
    char host[WIFI_HOST_MAXLEN + 1];
    wifi_manager_get_hostname(host, sizeof host);
    printf("hostname: %s\n", host);
    return 0;
}

// ---- auth (shared bearer / cluster token) ----------------------------------
// `auth`              -> "auth: set" | "auth: none"
// `auth set <token>`  -> store the token (required on writes once set)
// `auth clear`        -> remove it (API open again)
static int cmd_auth(int argc, char **argv)
{
    if (argc >= 2 && strcmp(argv[1], "set") == 0) {
        if (argc < 3) { printf("usage: auth set <token>\n"); return 0; }
        const char *why = auth_weak_reason(argv[2]);
        if (why) { printf("auth: rejected - token %s\n", why); return 0; }
        esp_err_t e = auth_set(argv[2]);
        if (e == ESP_OK) printf("auth: token set\n");
        else             printf("auth error: %s\n", esp_err_to_name(e));
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "clear") == 0) {
        auth_clear();
        printf("auth: cleared\n");
        return 0;
    }
    printf("auth: %s\n", auth_enabled() ? "set" : "none");
    return 0;
}

// ---- engine test commands --------------------------------------------------
static int cmd_prog_show(int argc, char **argv) {
    (void)argc; (void)argv;
    engine_dump();
    return 0;
}
static int cmd_prog_clear(int argc, char **argv) {
    (void)argc; (void)argv;
    esp_err_t e = engine_clear();
    printf(e == ESP_OK ? "Program cleared.\n" : "Clear failed: %s\n", esp_err_to_name(e));
    return 0;
}
static int cmd_obj_count(int argc, char **argv) {
    (void)argc; (void)argv;
    printf("%d objects loaded.\n", engine_obj_count());
    return 0;
}
static int cmd_scan_period(int argc, char **argv) {
    if (argc < 2) { printf("scan period = %u ms\n", (unsigned)engine_get_scan_ms()); return 0; }
    engine_set_scan_ms((uint32_t)atoi(argv[1]));
    printf("scan period = %u ms\n", (unsigned)engine_get_scan_ms());
    return 0;
}
static int cmd_prog_demo(int argc, char **argv) {
    (void)argc; (void)argv;
    // Ramp (triangle 0..150 over 1.5s) -> RgbLed.g : onboard WS2812 pulses green.
    static const char *demo =
        "{\"scan_ms\":50,\"objects\":["
        "{\"id\":1,\"type\":\"Ramp\",\"name\":\"pulse\",\"x\":40,\"y\":40,"
          "\"slots\":{\"min\":0,\"max\":150,\"periodMs\":1500,\"mode\":1,\"enable\":true}},"
        "{\"id\":2,\"type\":\"RgbLed\",\"name\":\"led\",\"x\":320,\"y\":40,"
          "\"slots\":{\"pin\":8,\"num\":1,\"r\":0,\"g\":0,\"b\":0}}"
        "],\"links\":[{\"src\":1,\"srcSlot\":\"out\",\"dst\":2,\"dstSlot\":\"g\"}]}";
    char err[80] = {0};
    esp_err_t e = engine_apply_json(demo, strlen(demo), err, sizeof(err));
    if (e == ESP_OK) printf("Demo loaded: Ramp 'pulse' -> RgbLed.g (onboard LED should pulse green)\n");
    else             printf("Demo failed: %s\n", err);
    return 0;
}
static int cmd_prog_live(int argc, char **argv) {
    (void)argc; (void)argv;
    char *j = engine_live_json();
    if (j) { printf("%s\n", j); free(j); }
    return 0;
}
static struct { struct arg_str *json; struct arg_end *end; } load_args;
static int cmd_prog_load(int argc, char **argv) {
    int nerr = arg_parse(argc, argv, (void **)&load_args);
    if (nerr != 0) { arg_print_errors(stderr, load_args.end, argv[0]); return 1; }
    char err[80] = {0};
    esp_err_t e = engine_apply_json(load_args.json->sval[0], strlen(load_args.json->sval[0]), err, sizeof(err));
    if (e == ESP_OK) printf("Program loaded (%d objects).\n", engine_obj_count());
    else             printf("Load failed: %s\n", err);
    return 0;
}
static int cmd_bacnet_status(int argc, char **argv) {
    (void)argc; (void)argv;
    char ip[16]; uint16_t port = 0; uint32_t inst = 0; int objs = 0; const char *name = "";
    bacnet_bridge_status(ip, sizeof(ip), &port, &inst, &objs, &name);
    printf("BACnet/IP : %s\n", bacnet_bridge_running() ? "running" : "stopped");
    printf("  device  : %lu (%s)\n", (unsigned long)inst, name ? name : "");
    printf("  ip:port : %s:%u\n", ip, port);
    printf("  objects : %d\n", objs);
    return 0;
}

// ---- heap ------------------------------------------------------------------
// Report real RAM headroom so program-capacity estimates can be grounded:
//   free    = current free heap (all caps)
//   min     = low-water mark since boot (captures worst transient, e.g. apply)
//   largest = largest single contiguous block (caps one calloc/cJSON malloc)
//   internal= free internal DRAM (what program_t + cJSON draw from)
static int cmd_heap(int argc, char **argv) {
    (void)argc; (void)argv;
    printf("HEAP free=%u min=%u largest=%u internal=%u objs=%d\n",
           (unsigned)esp_get_free_heap_size(),
           (unsigned)esp_get_minimum_free_heap_size(),
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DEFAULT),
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
           engine_obj_count());
    return 0;
}

static void register_simple(const char *cmd, const char *help,
                            esp_console_cmd_func_t func)
{
    const esp_console_cmd_t c = {
        .command = cmd, .help = help, .hint = NULL,
        .func = func, .argtable = NULL,
    };
    ESP_ERROR_CHECK(esp_console_cmd_register(&c));
}

void console_register_commands(void)
{
    set_args.ssid = arg_str1(NULL, NULL, "<ssid>", "network name");
    set_args.pass = arg_str0(NULL, NULL, "[password]", "password (omit for open)");
    set_args.end  = arg_end(2);
    const esp_console_cmd_t set_cmd = {
        .command = "wifi_set",
        .help = "Store Wi-Fi SSID and password in NVS (persistent)",
        .hint = NULL,
        .func = &cmd_wifi_set,
        .argtable = &set_args,
    };
    ESP_ERROR_CHECK(esp_console_cmd_register(&set_cmd));

    register_simple("config", "Interactive setup: ssid / password / hostname (blank keeps current)",
                    &cmd_config);
    register_simple("wifi_connect", "Connect using stored credentials",
                    &cmd_wifi_connect);
    register_simple("wifi_disconnect", "Disconnect from the network",
                    &cmd_wifi_disconnect);
    register_simple("wifi_status", "Show stored credentials and link status",
                    &cmd_wifi_status);
    register_simple("wifi_scan", "Scan for nearby APs (ssid/ch/rssi/auth/phy)",
                    &cmd_wifi_scan);
    register_simple("wifi_erase", "Erase stored credentials from NVS",
                    &cmd_wifi_erase);

    register_simple("host", "Get/set hostname: host [name]  (e.g. host ESP32_1A)", &cmd_host);
    register_simple("auth", "Device token: auth | auth set <token> | auth clear", &cmd_auth);

    register_simple("prog_show", "Dump the current control program as JSON", &cmd_prog_show);
    register_simple("prog_clear", "Clear the control program (empty sheet)", &cmd_prog_clear);
    register_simple("obj_count", "Show number of loaded objects", &cmd_obj_count);
    register_simple("scan_period", "Get/set engine scan period in ms: scan_period [ms]", &cmd_scan_period);
    register_simple("prog_demo", "Load a demo program (pulses the onboard LED)", &cmd_prog_demo);
    register_simple("prog_live", "Print live slot values as JSON", &cmd_prog_live);

    load_args.json = arg_str1(NULL, NULL, "<json>", "program JSON (double-quoted)");
    load_args.end  = arg_end(1);
    const esp_console_cmd_t load_cmd = {
        .command = "prog_load",
        .help = "Load a program from JSON (serial equivalent of POST /api/program)",
        .hint = NULL, .func = &cmd_prog_load, .argtable = &load_args,
    };
    ESP_ERROR_CHECK(esp_console_cmd_register(&load_cmd));

    register_simple("bacnet_status", "Show BACnet/IP server status", &cmd_bacnet_status);
    register_simple("heap", "Show free heap: free/min/largest-block/internal", &cmd_heap);
}
