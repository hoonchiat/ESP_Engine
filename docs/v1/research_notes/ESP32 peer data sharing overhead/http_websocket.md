# HTTP and WebSocket Transport Overhead for ESP32 Device-to-Device Live Data Sharing (ESP-IDF v5.4, LAN, plain HTTP/WS)

Scope: one ESP32 reading/writing live numeric points from another ESP32 over WiFi on a LAN, port 80, no TLS. Target chips ESP32-C6 (single core) and ESP32-S3 (dual core). Four patterns compared: (1) HTTP GET, fresh TCP per request; (2) HTTP GET with keep-alive; (3) one batched HTTP GET for many points; (4) persistent WebSocket client on the peer's push stream.

POLL vs PUSH classification (applies throughout):
- Patterns 1, 2, 3 are **POLL** — the reader generates traffic every update interval whether or not the value changed. Cost scales with poll rate x number of points/peers.
- Pattern 4 (WebSocket subscribe to a push stream) is **PUSH** — idle cost is ~zero application bytes; traffic is generated only when the server emits a frame (on change or on a fixed server tick). The reader holds one open socket and waits.

---

## Key Question 1: Per-request wire overhead (TCP handshake/slow-start/teardown vs HTTP headers), keep-alive amortization, and typical measured GET round-trip to esp_http_server

### Takeaway
A fresh-connection HTTP GET pays a full TCP handshake (3 packets, ~1 RTT before data) plus teardown (3–4 packets + TIME_WAIT) on top of ~200–300 bytes of HTTP request+response headers that dwarf a ~10-byte numeric payload; keep-alive pays the handshake only once and reduces each later request to a single request/response exchange. Measured end-to-end GET latency to the ESP-IDF httpd was ~61 ms in SoftAP mode and ~197–493 ms in station mode in one forum benchmark, with the large station-mode figure attributed to lwIP small-segment buffering (Nagle/delayed-ACK) on persistent connections.

### Cited Findings
- ESP-IDF httpd supports persistent connections "allowing for the reuse of the same connection (session) for several transfers," i.e. keep-alive avoids a new handshake per request — [Espressif esp_http_server docs](https://docs.espressif.com/projects/esp-idf/en/v5.4.4/esp32/api-reference/protocols/esp_http_server.html)
- Measured response latency (forum, AP vs station mode): "in AP mode, Arduino's WebServer takes in average 19 ms to respond, whereas ESP-IDF httpd takes 61 ms. In station mode, it's 197 vs 493 ms" for the same request — [esp32.com httpd performance thread, via search](https://esp32.com/viewtopic.php?p=142220)
- Cause of the high station-mode latency: a forum member suggested "lwIP may be buffering/delaying small pieces of data, and that setting TCP_NODELAY on the socket might help"; also "closing connections after each response, rather than keeping them persistent, would resolve the issue with the small responses, but at a cost" — [esp32.com httpd performance thread, via search](https://esp32.com/viewtopic.php?p=142220)
- Nagle + delayed-ACK interaction: Nagle withholds the last small segment until an ACK arrives, and the receiver may hold that ACK up to 200 ms; the standard fix is the `TCP_NODELAY` socket option (disable Nagle), with `TCP_QUICKACK` as the delayed-ACK lever but Linux-specific — [Microsoft Winsock KB214397](https://learn.microsoft.com/en-US/troubleshoot/windows/win32/data-segment-tcp-winsock); [Red Hat TCP_NODELAY guidance](https://access.redhat.com/documentation/en-us/red_hat_enterprise_linux_for_real_time/7/html/tuning_guide/tcp_nodelay_and_small_buffer_writes)
- Default lwIP MSS is 1440 bytes (range 536–1460), so a small numeric payload is far below one segment and slow-start never becomes a factor for single small responses — [ESP-IDF v5.4.4 lwip Kconfig (raw)](https://raw.githubusercontent.com/espressif/esp-idf/v5.4.4/components/lwip/Kconfig)
- Bare TCP echo round-trips over WiFi (not full HTTP) were reported at ~40–50 ms for a 512-byte echo and ~30 ms for an asyncio echo server, climbing to ~430 ms when the ESP32 was the client; WiFi power-save is a common cause of high RTT and is disabled with `esp_wifi_set_ps()` after `esp_wifi_start()` — [esp32.com, via search](https://esp32.com/viewtopic.php?p=71585); [MicroPython forum, via search](https://forum.micropython.org/viewtopic.php?p=48585)

### Inferences
- TCP 3-way handshake = 3 segments (SYN, SYN-ACK, ACK); the client can piggyback the GET on the final ACK, so a fresh-connection GET adds ~1 RTT of pure setup before the request is even sent, versus 0 setup RTT on a kept-alive connection. On a LAN where one RTT is a few ms (ideal) to tens of ms (WiFi), this is small in bytes but adds a full round-trip of latency per request.
- Teardown = FIN/ACK/FIN/ACK (3–4 small ~40-byte segments). The active closer then holds TIME_WAIT for 2xMSL. With `LWIP_TCP_MSL` defaulting to 60000 ms, that is a long-lived PCB per closed connection (see Q3) — a real cost of the fresh-connection-per-request pattern.
- HTTP header overhead per small GET is roughly: request line + Host + minimal headers ≈ 90–150 bytes; response status line + Content-Type + Content-Length + Connection ≈ 80–120 bytes. So ~200–300 bytes of header move a ~5–15 byte JSON value — a 20–60x framing-to-payload ratio. Keep-alive does not shrink these headers; it only removes the per-request handshake/teardown packets and the TIME_WAIT churn.
- The 61 ms (AP) vs 197–493 ms (station) gap and the "small responses" discussion strongly imply that without `TCP_NODELAY`, a small HTTP response on a persistent connection can eat a delayed-ACK stall of up to ~200 ms. For live polling this is the single biggest latency trap and must be mitigated with `TCP_NODELAY` on both ends and/or power-save off.

### Gaps
- No controlled Espressif benchmark of a minimal GET round-trip to esp_http_server; the 61/197/493 ms figures are a single forum report and are sdkconfig-dependent (the thread itself notes "performance of ESP-IDF may vary significantly depending on the values set in sdkconfig").
- Exact byte counts above are computed from standard HTTP/TCP structure, not from a measured ESP32 capture.

---

## Key Question 2: WebSocket handshake cost, per-message framing overhead (RFC 6455), and standing RAM cost of a held-open WS connection

### Takeaway
A WebSocket pays one HTTP Upgrade handshake once at connect, then each message carries only a 2–14-byte frame header (2 bytes base, +2 or +8 for extended length, +4 for the client mask); a small server->client numeric push is just a 2-byte header + payload, and a small client->server message is 6 bytes (2 + 4 mask). Idle application traffic is near zero. The standing cost is one TCP socket/PCB held open per connection plus its lwIP window/mailbox buffers.

### Cited Findings
- WebSocket frame header "varies from 2 bytes to 14 bytes depending on the payload length and maskedness": 2-byte common header, + optional 2- or 8-byte extended payload length (present if payload > 125 bytes), + optional 4-byte masking key (present if MASK bit is on) — [Chromium websocket_frame.h](https://chromium.googlesource.com/chromium/src/net/+/HEAD/websockets/websocket_frame.h)
- Client-to-server frames must be masked, so they always carry the 4-byte masking key; combined overhead is 2 bytes for a small unmasked (server->client) frame, 6 bytes for a small masked (client->server) frame, up to 14 bytes for a large masked frame — [Chromium websocket_frame.h](https://chromium.googlesource.com/chromium/src/net/+/HEAD/websockets/websocket_frame.h); framing structure per [RFC 6455 (inline errata)](https://www.rfc-editor.org/rfc/inline-errata/rfc6455.html)
- esp_http_server WebSocket support is a build-time option, `CONFIG_HTTPD_WS_SUPPORT`; an optional pre-handshake callback needs `CONFIG_HTTPD_WS_PRE_HANDSHAKE_CB_SUPPORT` — [Espressif esp_http_server docs](https://docs.espressif.com/projects/esp-idf/en/v5.4.4/esp32/api-reference/protocols/esp_http_server.html)
- Peak dynamic lwIP heap is driven by open connections: `lwip_dynamic_peek_memory = (lwip_udp_con_num * lwip_udp_conn) + (lwip_tcp_con_num * (lwip_tcp_tx_win_size + lwip_tcp_rx_win_size + lwip_tcp_conn))` — each held-open TCP connection (WS included) contributes its tx window + rx window + per-conn control block — [ESP-IDF v5.4.4 lwip guide](https://docs.espressif.com/projects/esp-idf/en/v5.4.4/esp32/api-guides/lwip.html)
- Default per-connection TCP window budget: `LWIP_TCP_WND_DEFAULT` = 5760 bytes and `LWIP_TCP_SND_BUF_DEFAULT` = 5760 bytes; `LWIP_TCP_RECVMBOX_SIZE` default 6 — [ESP-IDF v5.4.4 lwip Kconfig (raw)](https://raw.githubusercontent.com/espressif/esp-idf/v5.4.4/components/lwip/Kconfig)

### Inferences
- Framing comparison for a ~10-byte JSON numeric value: HTTP costs ~200–300 bytes of headers per exchange; a WebSocket server->client push costs ~2 bytes of header. That is roughly a 100x reduction in per-update framing bytes for the push direction, and it is paid once per actual update rather than once per poll.
- Standing RAM for a held-open WS connection is dominated by the lwIP send/receive window budget. With defaults that is up to ~5760 + 5760 ≈ 11.5 KB of window buffer *peak* per connection (allocated on demand, not all resident at idle), plus the tcp_pcb and the 6-entry recv mailbox. Holding N WS connections open therefore has a real, bounded heap cost that must fit alongside the application — this is the price PUSH pays for near-zero idle wire traffic.
- Idle WS traffic is zero application bytes; the only background traffic is optional WS ping/pong or TCP keepalive probes (the server keep-alive defaults, Q4, govern these). So a subscriber that wants a point "when it changes" pays nothing on the wire between changes, unlike any poll pattern.

### Gaps
- No Espressif-published figure for the exact incremental heap of one esp_http_server WS session (the docs give the formula and the window defaults but not a measured per-WS-session byte count).
- RFC 6455 section 5.2 frame diagram was not retrieved directly; framing numbers come from Chromium's implementation, which follows the RFC.

---

## Key Question 3: ESP-IDF server limits — max_open_sockets, lwIP socket/PCB ceilings, per-socket RAM, pool-full behavior, TIME_WAIT accumulation

### Takeaway
esp_http_server defaults to `max_open_sockets = 7` with 3 reserved for internal use (~4 usable clients), capped ultimately by `LWIP_MAX_SOCKETS` (default 10, max 253) and `LWIP_MAX_ACTIVE_TCP` (default 16). When the pool is full the server either refuses the new connection or, if `lru_purge_enable` is set, evicts the least-recently-used session. Fresh-connection-per-request polling churns TCP PCBs into TIME_WAIT/FIN_WAIT_2 (held for `LWIP_TCP_MSL` = 60 s / `LWIP_TCP_FIN_WAIT_TIMEOUT` = 20 s by default), which can exhaust the active-TCP pool under load.

### Cited Findings
- `HTTPD_DEFAULT_CONFIG()` defaults: `max_open_sockets = 7`, `backlog_conn = 5`, `lru_purge_enable = false`, `recv_wait_timeout = 5`, `send_wait_timeout = 5`, `keep_alive_enable = false`, `stack_size = 4096`, `max_uri_handlers = 8`, `max_resp_headers = 8` — [SourceVu HTTPD_DEFAULT_CONFIG macro (esp_http_server.h)](https://sourcevu.sysprogs.com/espressif/esp-idf/macros/HTTPD_DEFAULT_CONFIG)
- `max_open_sockets` = "Max number of sockets/clients connected at any time (3 sockets are reserved for internal working of the HTTP server)" — i.e. usable client count = setting minus 3 — [Espressif esp_http_server docs](https://docs.espressif.com/projects/esp-idf/en/v5.4.4/esp32/api-reference/protocols/esp_http_server.html)
- `lru_purge_enable` "Purge 'Least Recently Used' connection": when enabled and the socket limit is reached, the session with the earliest LRU counter is closed automatically to accept a new client — [Espressif esp_http_server docs](https://docs.espressif.com/projects/esp-idf/en/v5.4.4/esp32/api-reference/protocols/esp_http_server.html)
- Accept exhaustion symptom: if sockets aren't freed (e.g. async requests never marked complete) the server "eventually stops accepting connections and logs 'httpd_accept_conn: error in accept (23)'" — [Espressif esp_http_server docs](https://docs.espressif.com/projects/esp-idf/en/v5.4.4/esp32/api-reference/protocols/esp_http_server.html)
- `LWIP_MAX_SOCKETS` default 10, range 1–253 ("Max number of open sockets"); this is the hard cap on simultaneously connected sockets — [ESP-IDF v5.4.4 lwip Kconfig (raw)](https://raw.githubusercontent.com/espressif/esp-idf/v5.4.4/components/lwip/Kconfig); also stated as the cap in [Espressif esp-faq lwip](https://docs.espressif.com/projects/esp-faq/en/latest/software-framework/protocols/lwip.html)
- `LWIP_MAX_ACTIVE_TCP` default 16 (range 1–1024) and `LWIP_MAX_LISTENING_TCP` default 16 (range 1–1024) — these bound the number of active and listening TCP PCBs — [ESP-IDF v5.4.4 lwip Kconfig (raw)](https://raw.githubusercontent.com/espressif/esp-idf/v5.4.4/components/lwip/Kconfig)
- TIME_WAIT / FIN_WAIT_2 recycling: `LWIP_TCP_MSL` default 60000 ms and `LWIP_TCP_FIN_WAIT_TIMEOUT` default 20000 ms; "Reducing them closes TCP sockets in TIME_WAIT and FIN_WAIT_2 more quickly." Also "Reducing [LWIP_MAX_SOCKETS] also makes TCP sockets in the WAIT_CLOSE state close and get recycled sooner when a new socket is needed." — [ESP-IDF v5.4.4 lwip Kconfig (raw)](https://raw.githubusercontent.com/espressif/esp-idf/v5.4.4/components/lwip/Kconfig); [ESP-IDF v5.4.4 lwip guide](https://docs.espressif.com/projects/esp-idf/en/v5.4.4/esp32/api-guides/lwip.html)
- Per-connection RAM: peak dynamic lwIP heap formula `lwip_tcp_con_num * (tx_win + rx_win + tcp_conn)` with `LWIP_TCP_WND_DEFAULT` = `LWIP_TCP_SND_BUF_DEFAULT` = 5760 bytes default — [ESP-IDF v5.4.4 lwip guide](https://docs.espressif.com/projects/esp-idf/en/v5.4.4/esp32/api-guides/lwip.html); [ESP-IDF v5.4.4 lwip Kconfig (raw)](https://raw.githubusercontent.com/espressif/esp-idf/v5.4.4/components/lwip/Kconfig)
- Community note that raising `LWIP_MAX_SOCKETS` alone can be insufficient; one user raised `LWIP_MAX_ACTIVE_TCP` to 32 to help — [esp32.com HTTP server can't handle many requests, via search](https://esp32.com/viewtopic.php?p=98021)

### Inferences
- The server's effective concurrent-client ceiling is `min(max_open_sockets - 3, LWIP_MAX_SOCKETS - (other sockets in use), LWIP_MAX_ACTIVE_TCP - (listen + other PCBs))`. With stock defaults that is roughly 4 simultaneous HTTP/WS clients, raisable toward ~13 (16 active TCP minus listener and reserved) with sdkconfig changes.
- Pool-full behavior: with `lru_purge_enable = false` (the default) a new connection beyond the limit is not accepted — the SYN is left unanswered / connection refused from the peer's perspective until a slot frees. With `lru_purge_enable = true` the oldest session is dropped to admit the newcomer, which for a PUSH design means a WS subscriber can be silently evicted when too many peers connect. Choose deliberately.
- TIME_WAIT accumulation is the specific failure mode of Pattern 1 (fresh TCP per poll): at, say, 2 points x 5 Hz = 10 closes/s, with each closed connection holding a PCB for up to `2 x MSL` = 120 s, you can pile up on the order of hundreds of PCBs against a default `LWIP_MAX_ACTIVE_TCP` of 16 — the pool exhausts and new connects fail. Keep-alive (Pattern 2) and WS (Pattern 4) avoid this entirely because they do not close per update.

### Gaps
- Espressif does not publish an absolute byte figure for one TCP PCB (`tcp_conn` term in the formula is unspecified); only the window-buffer terms have numbers.
- Whether an over-limit SYN is dropped vs RST on ESP-IDF specifically is inferred from lwIP accept-backlog behavior, not a quoted Espressif statement.

---

## Key Question 4: esp_http_client — init/perform/cleanup per call vs reusing a handle with keep-alive; heap churn; connect overhead

### Takeaway
esp_http_client reuses the underlying TCP connection by default when the server allows it, and Espressif explicitly says reusing one handle for many requests makes operations "faster, less CPU intense and using less network resources"; a fresh init/perform/cleanup per call tears down and rebuilds the connection (and its buffers) every time. Keep-alive options (idle/interval/count) are exposed but default off in the handle.

### Cited Findings
- "Persistent connection means that the HTTP client can reuse the same connection for several exchanges." and "If the server does not request to close the connection with the Connection: close header, the connection is not dropped but is instead kept open and used for further requests." — [Espressif esp_http_client docs](https://docs.espressif.com/projects/esp-idf/en/v5.4.4/esp32/api-reference/protocols/esp_http_client.html)
- "esp_http_client will then attempt to reuse the same connection for the following transfers, thus making the operations faster, less CPU intense and using less network resources" — [Espressif esp_http_client docs](https://docs.espressif.com/projects/esp-idf/en/v5.4.4/esp32/api-reference/protocols/esp_http_client.html)
- "You can do any amount of calls to esp_http_client_perform while using the same esp_http_client_handle_t"; "re-using handles is a key to good performance with esp_http_client" — [Espressif esp_http_client docs](https://docs.espressif.com/projects/esp-idf/en/v5.4.4/esp32/api-reference/protocols/esp_http_client.html)
- `esp_http_client_cleanup` "might close all connections this handle has used and possibly has kept open until now" — so cleanup per call forces a reconnect next time — [Espressif esp_http_client docs](https://docs.espressif.com/projects/esp-idf/en/v5.4.4/esp32/api-reference/protocols/esp_http_client.html)
- Keep-alive config fields in `esp_http_client_config_t`: `keep_alive_enable` ("Enable keep-alive timeout", no default stated = off unless set), `keep_alive_idle` (default 5 s), `keep_alive_interval` (default 5 s), `keep_alive_count` (default 3) — [Espressif esp_http_client docs](https://docs.espressif.com/projects/esp-idf/en/v5.4.4/esp32/api-reference/protocols/esp_http_client.html)
- Constraint: "You must never call this function [perform] simultaneously from two places using the same client handle" — a reused handle is single-threaded, so one handle per peer, not shared across tasks — [Espressif esp_http_client docs](https://docs.espressif.com/projects/esp-idf/en/v5.4.4/esp32/api-reference/protocols/esp_http_client.html)

### Inferences
- init/perform/cleanup per call = per-request heap churn: the handle allocates request/response buffers and a transport/connection object on init and frees them on cleanup, plus a fresh DNS/connect and TCP handshake each time. Reusing the handle amortizes all of that; the only per-request work becomes formatting the request line and the request/response round-trip.
- "Connect overhead in ms" maps to the TCP-connect RTT plus any DNS; on a LAN with a numeric peer IP (no DNS) and power-save off, that is one WiFi RTT (single-digit to ~tens of ms per Q1's echo numbers). The dominant avoidable cost is paying that RTT (and the TIME_WAIT PCB) on every poll instead of once.
- For reading from several peers, the right shape is one long-lived esp_http_client handle per peer (keep-alive on), polled from a single task in sequence (handles are not reentrant), or a WS client per peer.

### Gaps
- No Espressif or benchmark source gives a specific millisecond number for esp_http_client_init+connect on ESP32; the connect RTT is inferred from the TCP-echo/handshake figures in Q1.
- `keep_alive_enable` default is not stated in the docs (inferred off-by-default from the field being an explicit enable with no default listed).

---

## Key Question 5: Scaling — N points from one peer (per-point vs batched vs WS), and scaling to a handful of peers

### Takeaway
Reading N points as N separate GETs multiplies the per-request header overhead and RTTs by N; one batched GET returns all N points under a single set of headers and one round-trip; a single WS stream carries all N points with ~2 bytes of framing per push and no per-point request at all. For a handful of peers, cost is one connection per peer in every pattern, so the per-peer standing/ churn costs (Q3, Q4) multiply by the peer count.

### Cited Findings
- Header re-send is the dominant bandwidth cost of polling: in a (non-ESP32) hands-on test, HTTP/1.1 long polling moved "884,698 bytes (7.4x)" more than WebSocket for the same 1,000 events, "mostly re-sent headers" — [daily.dev websocket vs sse vs long polling](https://daily.dev/posts/websocket-vs-sse-vs-long-polling-the-real-cost-of-1-000-events-wip1lzawd)
- esp_http_server persistent connections allow "reuse of the same connection (session) for several transfers," so batched or keep-alive polling reuses one socket rather than one per point — [Espressif esp_http_server docs](https://docs.espressif.com/projects/esp-idf/en/v5.4.4/esp32/api-reference/protocols/esp_http_server.html)
- Concurrency ceiling constrains fan-out: default usable server sockets ≈ 4 (max_open_sockets 7 − 3), raisable toward the `LWIP_MAX_ACTIVE_TCP` = 16 ceiling — so "a handful of peers" each holding a connection is within default range, but N-connections-per-peer (per-point sockets) is not — [SourceVu HTTPD_DEFAULT_CONFIG](https://sourcevu.sysprogs.com/espressif/esp-idf/macros/HTTPD_DEFAULT_CONFIG); [ESP-IDF v5.4.4 lwip Kconfig (raw)](https://raw.githubusercontent.com/espressif/esp-idf/v5.4.4/components/lwip/Kconfig)

### Inferences
- Per-update wire cost, N points, ~10-byte values:
  - Pattern 1 (fresh TCP per point): N x (handshake ~3 pkts + ~200–300 B headers + teardown ~3–4 pkts + TIME_WAIT PCB). Worst case by far; do not use for live polling of many points.
  - Pattern 2 (keep-alive, one GET per point): N x (~200–300 B headers + 1 RTT), handshake paid once. Header overhead still scales with N.
  - Pattern 3 (one batched GET of all N): 1 x (~200–300 B headers + 1 RTT) + N x (~10 B payload each). Header overhead is now amortized across all N points — the clear win among POLL patterns, and it also uses one socket and one round-trip regardless of N.
  - Pattern 4 (one WS stream, all N): connect once; thereafter each changed point = ~2 B header + ~10 B payload server->client, emitted only on change/tick. Lowest steady-state bytes and lowest latency; idle-cheap.
- Batching (Pattern 3) captures most of WebSocket's byte savings for a POLL design without holding a socket open per peer continuously — attractive when the reader controls its own cadence and does not need sub-poll-interval freshness.
- For a handful of peers, every pattern is one connection per peer, so multiply the per-peer standing cost: P peers of WS = P held-open sockets (P x ~window buffers, Q2/Q3); P peers of keep-alive polling = P idle-but-open sockets plus P x per-interval round-trips. Both fit comfortably under the 16-active-TCP ceiling for "a handful," but per-point sockets (P x N) would not.

### Gaps
- The 7.4x bytes figure is from commodity server/browser hardware, not ESP32, but the mechanism (re-sent headers) is transport-level and applies equally; magnitude on ESP32 not independently measured here.
- No source gives an ESP32 measurement of batched-vs-per-point GET latency specifically.

---

## Key Question 6: Reliability on lossy WiFi — TCP retransmit/stall, dropped poll vs held-open WS, reconnect cost, last-value semantics

### Takeaway
On lossy WiFi a lost segment triggers lwIP TCP retransmission (adding RTO-scale delay to that exchange) rather than data loss; a dropped poll in Pattern 1/2 just means that one GET times out and is retried next interval (last value simply goes stale until the next successful poll), whereas a WS that loses its connection stays "connected" through brief losses via retransmit but, on a real disconnect, needs an explicit reconnect + re-handshake and a resync of current values. Power-save amplifies tail latency in every pattern.

### Cited Findings
- WiFi power-save is a primary cause of high and variable RTT on ESP32 ("The high RTT is mostly because of WiFi power-save"), tunable via `esp_wifi_set_ps()` and the AP's DTIM interval; one Arduino user saw ping "varies from 1ms to 700ms and sometime timeouts" — [esp32.com, via search](https://esp32.com/viewtopic.php?p=71585); [esp32.com latency thread, via search](https://esp32.com/viewtopic.php?p=146175)
- Small-response stalls up to ~200 ms come from Nagle/delayed-ACK on persistent connections; `TCP_NODELAY` is the mitigation — relevant because a kept-alive poll or a WS carrying tiny frames can hit this on every message if not disabled — [esp32.com httpd performance thread, via search](https://esp32.com/viewtopic.php?p=142220); [Microsoft Winsock KB214397](https://learn.microsoft.com/en-US/troubleshoot/windows/win32/data-segment-tcp-winsock)
- TIME_WAIT/FIN_WAIT_2 and WAIT_CLOSE recycling timers (`LWIP_TCP_MSL` 60 s, `LWIP_TCP_FIN_WAIT_TIMEOUT` 20 s) mean that after a lossy disconnect the stack holds the old PCB for tens of seconds unless these are lowered — this slows reconnect-churn recovery in the fresh-connection pattern — [ESP-IDF v5.4.4 lwip Kconfig (raw)](https://raw.githubusercontent.com/espressif/esp-idf/v5.4.4/components/lwip/Kconfig)
- A held-open connection keeps streaming through transient conditions; the general real-time guidance is that WebSocket "keeps one connection open" while short polling intervals add overhead and round-trip delay — [search summary of WebSocket vs HTTP polling comparisons](https://websocket.org/comparisons/long-polling/)

### Inferences
- Dropped-poll semantics (Pattern 1/2/3 = POLL): a lost request or response just fails that one poll; the reader keeps its last-known value and tries again next interval. This is inherently "last-value, eventually-consistent" and self-healing — no explicit reconnect logic needed, because a fresh request re-establishes everything. This is POLL's reliability advantage: statelessness.
- Held-open WS semantics (Pattern 4 = PUSH): brief WiFi loss is masked by TCP retransmit (the socket survives), so it rides out glitches better than a poll that happens to land during the glitch. But a genuine disconnect (AP roam, long outage, keepalive failure per Q4 defaults) drops the stream; the client must detect it (TCP keepalive / ping timeout), reconnect, redo the HTTP Upgrade, and re-subscribe. During that window the subscriber receives nothing, so it must treat its cached value as stale and the server should send a full snapshot on (re)subscribe to restore last-value semantics.
- Net reliability trade: POLL is simpler and self-resynchronizing but wastes bandwidth and has coarse freshness (= poll interval); PUSH is bandwidth-optimal and low-latency but needs explicit reconnect + resync handling and holds a socket/heap per peer. On lossy WiFi, a PUSH design should pair a server-side periodic full-snapshot (or change+heartbeat) with client reconnect so a missed frame or a dropped socket cannot leave a point permanently wrong.
- Mitigations that apply to all patterns on this hardware: disable WiFi power-save (or tune DTIM) for latency; set `TCP_NODELAY` to avoid the ~200 ms small-segment stall; lower `LWIP_TCP_MSL`/`FIN_WAIT_TIMEOUT` if reconnect-churn exhausts PCBs.

### Gaps
- No ESP-IDF-specific measurement of retransmission timeout (RTO) values or of WS reconnect time after WiFi loss was found; RTO behavior is standard lwIP TCP but not quantified in a cited ESP32 source here.
- The "WS rides out glitches better" claim rests on general real-time comparison sources plus TCP mechanics, not an ESP32-specific lossy-link benchmark.

---

## Summary table (per-update cost and standing cost by pattern)

| Pattern | Model | Per-update wire cost (small numeric value) | Standing cost | Key risk |
|---|---|---|---|---|
| 1. HTTP GET, fresh TCP/request | POLL | handshake (3 pkts, +1 RTT) + ~200–300 B headers + teardown (3–4 pkts) + TIME_WAIT PCB (up to 2xMSL=120 s) | none between polls, but PCBs linger | TIME_WAIT exhausts `LWIP_MAX_ACTIVE_TCP`=16 under rate |
| 2. HTTP GET, keep-alive | POLL | ~200–300 B headers + 1 RTT per point; handshake once | 1 open socket/peer (idle) | ~200 ms delayed-ACK stall without `TCP_NODELAY` |
| 3. Batched HTTP GET (N points) | POLL | ~200–300 B headers + 1 RTT total + ~10 B x N payload | 1 open socket/peer (idle) | freshness limited to poll interval |
| 4. WebSocket subscribe (push) | PUSH | ~2 B frame header + ~10 B payload, server->client, only on change/tick | 1 open socket/peer + lwIP window buffers (up to ~11.5 KB peak/conn) + tcp_pcb + recvmbox | reconnect + resync on disconnect; heap/peer |

Defaults that bound all of this (ESP-IDF v5.4.x, from cited sources): `max_open_sockets`=7 (−3 reserved ≈ 4 usable), `LWIP_MAX_SOCKETS`=10 (max 253), `LWIP_MAX_ACTIVE_TCP`=16, `LWIP_MAX_LISTENING_TCP`=16, `LWIP_TCP_MSS`=1440, `LWIP_TCP_WND_DEFAULT`=`LWIP_TCP_SND_BUF_DEFAULT`=5760 B, `LWIP_TCP_RECVMBOX_SIZE`=6, `LWIP_TCP_MSL`=60000 ms, `LWIP_TCP_FIN_WAIT_TIMEOUT`=20000 ms; httpd keep-alive idle/interval=5 s, count=3; `lru_purge_enable`=false.
