// esp_netif.h shim - just enough for bacnet_bridge.c / net_remote.c, which only ask
// for the local interface's IPv4 address + netmask (to compute the BACnet/IP
// broadcast and to fill the device address). esp_netif_get_ip_info() reports the
// host's primary non-loopback IPv4 adapter (see net_shim.c); the opaque handle is
// never dereferenced.
#pragma once

#include <stdint.h>
#include "esp_err.h"

typedef struct { uint32_t addr; } esp_ip4_addr_t;   // network byte order (like in_addr.s_addr)

typedef struct {
    esp_ip4_addr_t ip;
    esp_ip4_addr_t netmask;
    esp_ip4_addr_t gw;
} esp_netif_ip_info_t;

// Generic IP address (IPv4 only on this shim) - used by mdns results in net_remote.c.
#define ESP_IPADDR_TYPE_V4 0
typedef struct {
    union { esp_ip4_addr_t ip4; } u_addr;
    uint8_t type;
} esp_ip_addr_t;

// Format an IPv4 address (network byte order) as dotted-quad into dst. Returns dst.
char *esp_ip4addr_ntoa(const esp_ip4_addr_t *addr, char *dst, uint8_t size);

typedef struct esp_netif_obj esp_netif_t;           // opaque; the shim hands back a non-NULL sentinel

esp_netif_t *esp_netif_get_handle_from_ifkey(const char *if_key);
esp_err_t    esp_netif_get_ip_info(esp_netif_t *esp_netif, esp_netif_ip_info_t *ip_info);

// IP formatting helpers (lwIP/esp provide these). addr is network byte order, so the
// low byte is the first dotted octet.
#define IPSTR "%u.%u.%u.%u"
#define IP2STR(a) (unsigned)((a)->addr & 0xff),        (unsigned)(((a)->addr >> 8)  & 0xff), \
                  (unsigned)(((a)->addr >> 16) & 0xff), (unsigned)(((a)->addr >> 24) & 0xff)
