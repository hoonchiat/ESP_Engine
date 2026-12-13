// esp_websocket_client.h shim -> a Winsock WebSocket *client* (net_clients_win.c).
// net_remote.c starts one per peer to subscribe to that peer's /ws live stream. Each
// client runs a background thread: connect -> handshake -> fire CONNECTED -> deliver
// each complete text message as one WEBSOCKET_EVENT_DATA -> reconnect on drop.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

// esp_event.h provides this on the device; the handler signature needs it.
typedef const char *esp_event_base_t;

typedef struct esp_websocket_client *esp_websocket_client_handle_t;

typedef enum {
    WEBSOCKET_EVENT_ANY = -1,
    WEBSOCKET_EVENT_ERROR = 0,
    WEBSOCKET_EVENT_CONNECTED,
    WEBSOCKET_EVENT_DISCONNECTED,
    WEBSOCKET_EVENT_DATA,
    WEBSOCKET_EVENT_CLOSED,
    WEBSOCKET_EVENT_MAX,
} esp_websocket_event_id_t;

// Delivered as the event_data on WEBSOCKET_EVENT_DATA. This shim hands the whole
// reassembled message in one event (payload_offset 0, data_len == payload_len).
typedef struct {
    const char *data_ptr;
    int   data_len;
    int   op_code;         // 0x01 text, 0x02 binary, 0x08 close, 0x09 ping, 0x0A pong
    int   payload_len;     // total message length
    int   payload_offset;  // offset of this chunk within the message
    bool  fin;
} esp_websocket_event_data_t;

typedef struct {
    const char *uri;              // ws://host[:port]/path
    int   buffer_size;
    int   reconnect_timeout_ms;
    int   network_timeout_ms;
    int   task_stack;             // ignored on Windows (default thread stack)
    int   task_prio;              // ignored
    bool  disable_auto_reconnect;
} esp_websocket_client_config_t;

typedef void (*esp_websocket_event_handler_t)(void *handler_arg, esp_event_base_t base,
                                              int32_t event_id, void *event_data);

esp_websocket_client_handle_t esp_websocket_client_init(const esp_websocket_client_config_t *config);
esp_err_t esp_websocket_register_events(esp_websocket_client_handle_t client, int32_t event,
                                        esp_websocket_event_handler_t cb, void *arg);
esp_err_t esp_websocket_client_start(esp_websocket_client_handle_t client);
esp_err_t esp_websocket_client_stop(esp_websocket_client_handle_t client);
esp_err_t esp_websocket_client_destroy(esp_websocket_client_handle_t client);
