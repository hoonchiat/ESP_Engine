// port_compat.h - small libc gaps on MinGW that ESP-IDF's newlib provides.
// Force-included (-include port_compat.h) so the sources see these without edits.
#pragma once

#include <stddef.h>

// esp_restart()/heap/RNG are "always available" on ESP-IDF; some sources (e.g.
// bacnet_bridge.c) call esp_restart() without including esp_system.h, relying on a
// transitive include that our leaner shim chain doesn't provide. Pull it in here.
#include "esp_system.h"

// BSD-style bounded string copies (not in the MSVCRT/UCRT libc). Implemented in
// src/compat_win.c.
size_t strlcpy(char *dst, const char *src, size_t size);
size_t strlcat(char *dst, const char *src, size_t size);
