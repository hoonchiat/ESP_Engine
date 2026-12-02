// web_api.h - control-engine REST API (and WebSocket) handlers.
#pragma once

#include "esp_http_server.h"

#ifdef __cplusplus
extern "C" {
#endif

// Register /api/meta, /api/program (GET/POST) and /ws on an existing server.
void web_api_register(httpd_handle_t server);

#ifdef __cplusplus
}
#endif
