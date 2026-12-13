// compat_win.c - BSD strlcpy/strlcat (absent from the MSVCRT/UCRT libc).
#include <string.h>
#include "port_compat.h"

static size_t sl_strnlen(const char *s, size_t maxlen) {
    size_t n = 0;
    while (n < maxlen && s[n]) n++;
    return n;
}

size_t strlcpy(char *dst, const char *src, size_t size) {
    size_t srclen = strlen(src);
    if (size) {
        size_t n = (srclen < size - 1) ? srclen : size - 1;
        memcpy(dst, src, n);
        dst[n] = '\0';
    }
    return srclen;   // length it tried to create
}

size_t strlcat(char *dst, const char *src, size_t size) {
    size_t dlen = sl_strnlen(dst, size);
    size_t slen = strlen(src);
    if (dlen == size) return size + slen;   // dst not NUL-terminated within size
    size_t avail = size - dlen - 1;
    size_t n = (slen < avail) ? slen : avail;
    memcpy(dst + dlen, src, n);
    dst[dlen + n] = '\0';
    return dlen + slen;
}
