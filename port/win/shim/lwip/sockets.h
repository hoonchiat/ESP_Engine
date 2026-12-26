// lwip/sockets.h shim -> Winsock.
//
// The ESP sources use the lwIP BSD-socket API (socket/bind/recvfrom/sendto/
// setsockopt/close + sockaddr_in/htons/...). On Windows those names come from
// winsock2.h/ws2tcpip.h almost unchanged, so this header just pulls Winsock in and
// patches the two incompatibilities:
//
//   * close(fd)      - lwIP closes a socket with close(); Windows needs
//                      closesocket(). It is also how web_api.c's /ws close hook asks
//                      httpd_win.c to drop a connection, where the "fd" is a
//                      synthetic connection id, not an OS socket. esp_shim_close_fd()
//                      routes by value: ids are allocated at/above 0x40000000
//                      (see conn_alloc in httpd_win.c), real SOCKETs are far smaller.
//                      A macro (not a wrapper fn) so it overrides the CRT close().
//   * SO_RCVTIMEO    - lwIP/POSIX take a `struct timeval`; Winsock wants a DWORD of
//     / SO_SNDTIMEO    milliseconds. esp_shim_setsockopt() converts just these two
//                      and passes everything else straight through. bacnet_bridge.c
//                      sets a 50 ms recv timeout this way; without the conversion
//                      Winsock would read tv_sec (0) and block forever.
#pragma once

// Keep windows.h (pulled in by winsock2.h) from dragging in the OLE/COM headers,
// whose <wtypes.h> defines VT_BOOL and collides with engine.h's val_type_t enum.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <winsock2.h>
#include <ws2tcpip.h>

// Implemented in net_shim.c / httpd_win.c (which include winsock directly, not this
// header, so the macros below never shadow their own setsockopt()/close() calls).
int esp_shim_close_fd(int fd);
int esp_shim_getpeername(int fd, void *addr, int *len);   // fd: an httpd connection id
int esp_shim_setsockopt(int s, int level, int optname, const void *optval, int optlen);

#ifndef close
#define close(fd) esp_shim_close_fd((int)(fd))
#endif

#define getpeername(fd, addr, len) esp_shim_getpeername((int)(fd), (addr), (int *)(len))

#define setsockopt(s, level, optname, optval, optlen) \
    esp_shim_setsockopt((int)(s), (int)(level), (int)(optname), (const void *)(optval), (int)(optlen))
