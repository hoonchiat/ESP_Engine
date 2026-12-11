// web_api.h - control-engine REST API (and WebSocket) handlers.
#pragma once

#include "esp_http_server.h"

#ifdef __cplusplus
extern "C" {
#endif

// Register /api/meta, /api/program (GET/POST) and /ws on an existing server.
void web_api_register(httpd_handle_t server);

// httpd socket-close hook: reclaim a WebSocket client slot the moment its socket
// is closed for any reason (client FIN, error, LRU purge, shutdown), then close
// the socket. Assign to httpd_config_t.close_fn before httpd_start so no stale
// /ws fd ever lingers and blocks later clients (e.g. a second browser).
void web_api_on_sock_close(httpd_handle_t hd, int sockfd);

#ifdef __cplusplus
}
#endif
