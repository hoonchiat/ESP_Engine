// net_shim.c - Winsock-side glue shared by the BACnet/IP bridge and the peer-net
// layer:
//   * esp_shim_setsockopt() - passes most options straight to Winsock, but converts
//     SO_RCVTIMEO / SO_SNDTIMEO from the POSIX `struct timeval` the ESP code passes
//     into the DWORD-of-milliseconds Winsock expects.
//   * esp_netif_*()         - reports the host's primary non-loopback IPv4 adapter
//     (address + netmask) so the bridge can compute the BACnet/IP broadcast address.
//
// This file includes winsock directly and does NOT include "lwip/sockets.h", so the
// close()/setsockopt() macros defined there never shadow the real calls made here.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN   // avoid OLE headers (VT_BOOL etc.)
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "esp_netif.h"

// ---- WSAStartup guard -----------------------------------------------------
// httpd_win.c also starts Winsock, but the BACnet socket may be created on its own
// task before/without the web server, so ensure it here too (WSAStartup is ref-counted).
static void wsa_ensure(void) {
    static volatile long done = 0;
    if (InterlockedCompareExchange(&done, 1, 0) == 0) {
        WSADATA w;
        WSAStartup(MAKEWORD(2, 2), &w);
    }
}

// ---- setsockopt with timeval->ms translation ------------------------------
int esp_shim_setsockopt(int s, int level, int optname, const void *optval, int optlen) {
    wsa_ensure();
    if (level == SOL_SOCKET && (optname == SO_RCVTIMEO || optname == SO_SNDTIMEO) &&
        optval && optlen == (int)sizeof(struct timeval)) {
        const struct timeval *tv = (const struct timeval *)optval;
        DWORD ms = (DWORD)tv->tv_sec * 1000u + (DWORD)tv->tv_usec / 1000u;
        return setsockopt((SOCKET)s, level, optname, (const char *)&ms, (int)sizeof(ms));
    }
    return setsockopt((SOCKET)s, level, optname, (const char *)optval, optlen);
}

// ---- esp_netif: primary IPv4 adapter --------------------------------------
static int      s_have_ip = 0;
static uint32_t s_ip_net  = 0;   // network byte order
static uint32_t s_mask_net = 0;

static void detect_primary_ipv4(void) {
    if (s_have_ip) return;
    wsa_ensure();

    // Fallback: loopback /8 (works for same-host BACnet/IP testing).
    s_ip_net   = htonl(INADDR_LOOPBACK);   // 127.0.0.1
    s_mask_net = htonl(0xFF000000u);       // 255.0.0.0

    ULONG sz = 0;
    ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    if (GetAdaptersAddresses(AF_INET, flags, NULL, NULL, &sz) != ERROR_BUFFER_OVERFLOW || sz == 0) {
        s_have_ip = 1;
        return;
    }
    IP_ADAPTER_ADDRESSES *buf = (IP_ADAPTER_ADDRESSES *)malloc(sz);
    if (!buf) { s_have_ip = 1; return; }

    if (GetAdaptersAddresses(AF_INET, flags, NULL, buf, &sz) == NO_ERROR) {
        for (IP_ADAPTER_ADDRESSES *a = buf; a; a = a->Next) {
            if (a->OperStatus != IfOperStatusUp) continue;
            if (a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
            for (IP_ADAPTER_UNICAST_ADDRESS *u = a->FirstUnicastAddress; u; u = u->Next) {
                if (u->Address.lpSockaddr->sa_family != AF_INET) continue;
                struct sockaddr_in *sin = (struct sockaddr_in *)u->Address.lpSockaddr;
                ULONG prefix = u->OnLinkPrefixLength;   // e.g. 24
                if (prefix == 0 || prefix > 32) prefix = 24;
                s_ip_net   = sin->sin_addr.s_addr;
                s_mask_net = htonl(prefix == 0 ? 0u : (0xFFFFFFFFu << (32 - prefix)));
                s_have_ip  = 1;
                free(buf);
                return;
            }
        }
    }
    free(buf);
    s_have_ip = 1;   // keep the loopback fallback
}

esp_netif_t *esp_netif_get_handle_from_ifkey(const char *if_key) {
    (void)if_key;
    static int sentinel;
    return (esp_netif_t *)&sentinel;   // non-NULL; never dereferenced
}

esp_err_t esp_netif_get_ip_info(esp_netif_t *esp_netif, esp_netif_ip_info_t *ip_info) {
    (void)esp_netif;
    if (!ip_info) return ESP_FAIL;
    detect_primary_ipv4();
    ip_info->ip.addr      = s_ip_net;
    ip_info->netmask.addr = s_mask_net;
    ip_info->gw.addr      = 0;
    return ESP_OK;
}
