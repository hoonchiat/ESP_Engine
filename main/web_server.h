// web_server.h - minimal HTTP server exposing a status page + JSON API.
#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Start the HTTP server (idempotent). Safe to call before Wi-Fi connects;
// it becomes reachable once the station gets an IP.
esp_err_t web_server_start(void);

// Stop the HTTP server if running.
void web_server_stop(void);

#ifdef __cplusplus
}
#endif
