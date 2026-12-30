// ai_relay_win.h - sends one AI request to OpenCode for the page. OpenCode does not answer
// requests that come from a web page, so the program sends them (Windows only).
#pragma once
#include <stdint.h>

// Starts a request in the background. NULL when it has started (*id is set), else the reason.
const char *ai_relay_start(const char *key, const char *body, uint32_t *id);
// {"done":false}, or {"done":true,"status":N,"body":"..."} once, or {"done":true,"status":0,"error":"..."}.
// NULL for an unknown id. The caller frees it.
char *ai_relay_result(uint32_t id);
