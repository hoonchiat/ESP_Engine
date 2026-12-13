// mdns.h shim - types + query API used by net_remote.c's peer discovery. mDNS
// auto-discovery is NOT implemented on the Windows port (no responder integration);
// mdns_query_ptr() returns no results, so discovery relies on the manual-peer list
// (net_remote_manual_add, persisted in NVS). The types must still be complete so
// net_remote.c compiles.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_netif.h"   // esp_ip_addr_t / esp_ip4_addr_t / ESP_IPADDR_TYPE_V4

typedef struct mdns_ip_addr_s {
    esp_ip_addr_t addr;
    struct mdns_ip_addr_s *next;
} mdns_ip_addr_t;

typedef struct {
    char *key;
    char *value;
    bool  value_set;
} mdns_txt_item_t;

// Subset of esp-idf's mdns_result_t: only the fields net_remote.c reads.
typedef struct mdns_result_s {
    struct mdns_result_s *next;
    char            *instance_name;
    char            *hostname;
    uint16_t         port;
    mdns_txt_item_t *txt;
    size_t           txt_count;
    mdns_ip_addr_t  *addr;
} mdns_result_t;

esp_err_t mdns_query_ptr(const char *service_type, const char *proto, uint32_t timeout,
                         size_t max_results, mdns_result_t **results);
void      mdns_query_results_free(mdns_result_t *results);
