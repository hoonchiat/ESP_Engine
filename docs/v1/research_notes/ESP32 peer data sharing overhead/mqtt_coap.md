# MQTT (broker pub/sub) and CoAP Observe (RFC 7641) as ESP32 LAN peer-to-peer transports

Scope note: assessment is for a LAN-only, no-cloud, peer-to-peer ESP32-C6 / ESP32-S3 system on
ESP-IDF v5.4, where NO broker and NO CoAP stack exist today. "Dozens of numeric points, a handful
of peers." Both transports are PUSH-capable (MQTT publish-on-change; CoAP Observe notify-on-change),
in contrast to the HTTP polling the project's current `net_remote.c` uses. Byte counts labelled
"inference" are computed from protocol structure, not quoted from a benchmark.

---

## Q1. MQTT: connection model, packet overhead, QoS, retained/keepalive/LWT, and the broker requirement

### Takeaway
MQTT is a star topology: every device holds one persistent TCP session to a central broker and
all traffic (publish and subscribe) flows through it. Per-message wire overhead is tiny (2-byte
fixed header + 2-byte topic-length + topic string; +2 bytes packet-ID only for QoS>0), but the
model's real cost in a no-cloud peer-to-peer LAN is the broker itself — you must add a box or run a
(weak, Arduino-oriented) broker on an ESP32, creating a single point of failure that did not exist.

### Cited Findings
- MQTT fixed header is 2 bytes minimum: byte 1 = control field (top 4 bits = packet type), byte 2 = Remaining Length (covers variable header + payload, excludes its own bytes). Remaining Length can run 1–4 bytes, so the fixed header is 2–5 bytes. — [HiveMQ MQTT Packets Guide](https://www.hivemq.com/blog/mqtt-packets-comprehensive-guide/)
- Maximum MQTT packet size is 268,435,455 bytes (~256 MB) via the 4-byte Remaining Length; max topic name is 65,535 bytes (2-byte topic-length field). — [HiveMQ MQTT Packets Guide](https://www.hivemq.com/blog/mqtt-packets-comprehensive-guide/)
- CONNECT carries no packet identifier; a minimal CONNECT is ~14 bytes per one secondary source. The variable header is 10 bytes: 2-byte protocol-name length + 4 bytes "MQTT" + 1-byte protocol level + 1-byte connect flags + 2-byte Keep Alive. Will topic/username/password add payload bytes when their flags are set. — [HiveMQ MQTT Packets Guide](https://www.hivemq.com/blog/mqtt-packets-comprehensive-guide/)
- SUBSCRIBE fixed header is always 2 bytes, then a 2-byte packet identifier, then per-topic: 2-byte topic-length + topic filter + 1 byte requested QoS. — [HiveMQ MQTT Packets Guide](https://www.hivemq.com/blog/mqtt-packets-comprehensive-guide/)
- PUBLISH overhead = 2-byte fixed header + 2-byte topic length + topic string + payload, with NO extra control packets at QoS 0; the 2-byte packet identifier is present only when QoS > 0. — [HiveMQ MQTT Packets Guide](https://www.hivemq.com/blog/mqtt-packets-comprehensive-guide/); packet-identifier-only-when-QoS>0 corroborated by [WebSearch summary of OASIS/Solace conformance](https://docs.solace.com/API/MQTT-311-Prtl-Conformance-Spec/MQTT%20Control%20Packet%20format.htm)
- QoS 2 uses four control packets and two round trips (PUBLISH→PUBREC→PUBREL→PUBCOMP); QoS 1 is PUBLISH→PUBACK. — [HiveMQ MQTT Packets Guide](https://www.hivemq.com/blog/mqtt-packets-comprehensive-guide/)
- RETAIN is a bit in the PUBLISH control field — adds no bytes; when set, the broker stores the message as the last-known-good value and delivers it to any future subscriber of that topic. — [HiveMQ MQTT Packets Guide](https://www.hivemq.com/blog/mqtt-packets-comprehensive-guide/)
- Keepalive: PINGREQ/PINGRESP use only the 2-byte fixed header (each ~2 bytes). The Keep Alive interval is set in CONNECT; the client sends PINGREQ periodically, broker replies PINGRESP. — [HiveMQ MQTT Packets Guide](https://www.hivemq.com/blog/mqtt-packets-comprehensive-guide/)
- Last Will & Testament: the Will flag in CONNECT tells the broker to store a will message (topic+payload in the CONNECT payload) and publish it if the client drops without a clean DISCONNECT. — [HiveMQ MQTT Packets Guide](https://www.hivemq.com/blog/mqtt-packets-comprehensive-guide/)
- MQTT "relies on a broker"; the broker provides shared services such as retained messages and lets you inspect/manage devices and messages. It uses a persistent TCP connection (reliability, fragmentation, ordering come from TCP). — [HiveMQ MQTT vs CoAP](https://www.hivemq.com/blog/mqtt-vs-coap-for-iot/)
- ESP32-as-broker feasibility (uMQTTBroker, martin-ger): older README states "at least 8 [clients] have been tested, memory is the issue"; the library is written for ESP8266 Arduino, so ESP32 behaviour is untested in the sources. — [uMQTTBroker GitHub](https://github.com/martin-ger/uMQTTBroker)
- A comparable ESP broker, TinyMqtt, estimates ~1 KB RAM per client, making ">30 clients critical." — [TinyMqtt GitHub](https://github.com/hsaturn/TinyMqtt)
- ESP32 Wi-Fi SoftAP supports up to ~10 Wi-Fi connections (a separate limit from TCP/MQTT clients); running many broker TCP clients also forces raising lwIP `LWIP_MAX_SOCKETS`/`LWIP_MAX_ACTIVE_TCP` (e.g. to 32). — [esp32.com forum](https://esp32.com/viewtopic.php?p=1369); [core-electronics forum](https://forum.core-electronics.com.au/t/esp32-wrover-max-number-of-clients/5938)
- PicoMQTT and EmbeddedMqttBroker are other ESP32/ESP8266 broker+client libraries (Arduino ecosystem). — [CNX Software: PicoMQTT](https://www.cnx-software.com/2023/04/18/picomqtt-an-mqtt-client-broker-library-for-esp8266-and-esp32/); [EmbeddedMqttBroker GitHub](https://github.com/alexCajas/EmbeddedMqttBroker)

### Inferences
- A single scalar update (e.g. `"25.5"` = 4 payload bytes to topic `esp/s3/ramp/out` ≈ 15 chars) at QoS 0 costs ≈ 2 + 2 + 15 + 4 = **~23 MQTT bytes**, plus per-TCP-segment overhead (20 B TCP + 20 B IPv4 ≈ 40 B) → ~60–65 B on the wire, plus a periodic TCP ACK. Shorter topics shrink this; QoS 1/2 add the 2-byte packet-ID plus the ACK/REC/REL/COMP packets (each ~4 B + its own TCP segment).
- In a no-cloud peer-to-peer LAN the broker has nowhere "free" to live: either a dedicated always-on box (Raspberry Pi / mini-PC running Mosquitto or EMQX) or an ESP32 acting as broker. The ESP32-broker route uses Arduino-ecosystem libraries (uMQTTBroker/PicoMQTT/TinyMqtt), not ESP-IDF-native components, and is RAM-bound to roughly single-digit–to–low-tens clients. Either way it is new infrastructure and a single point of failure for all peer data.
- Topics scale cheaply: one TCP connection carries unlimited topics, so "dozens of points" = dozens of topics over the same session — no extra connections. This is MQTT's main scaling advantage over per-resource CoAP relationships.

### Gaps
- No ESP-IDF-measured flash/RAM footprint for the esp-mqtt *client* was found (see Q3).
- No documented, measured maximum-client number for uMQTTBroker/PicoMQTT specifically on ESP32 (C6/S3); sources give ESP8266 anecdotes and RAM-budget estimates only.

---

## Q2. CoAP Observe (RFC 7641): registration, byte overhead, CON vs NON, UDP reliability, re-registration, multicast

### Takeaway
CoAP is brokerless and peer-to-peer native: a device is both client and server over UDP, and
Observe turns a REST GET into a server-push subscription. Per-notification overhead is a 4-byte
header + token + a few TLV option bytes (far below HTTP; comparable to or slightly above MQTT's
app bytes but with only 8-byte UDP vs 20-byte TCP transport cost and no standing connection).
Reliability is DIY: confirmable (CON) messages retransmit, non-confirmable (NON) do not, and the
observe relationship must be periodically re-verified/re-registered.

### Cited Findings
- CoAP base header is a fixed 4 bytes (contains version, type, token length, code, 16-bit Message ID); a header-only message is 4 bytes. — [Wikipedia: CoAP](https://en.wikipedia.org/wiki/Constrained_Application_Protocol); structure per [RFC 7252](https://www.rfc-editor.org/rfc/rfc7252)
- Token is variable 0–8 bytes (length in header's low 4 bits); RFC 8974 extends beyond 8. Options follow in compact TLV encoding; payload (if any) is introduced by a 1-byte `0xFF` marker and runs to end of datagram. — [Wikipedia: CoAP](https://en.wikipedia.org/wiki/Constrained_Application_Protocol)
- Registration: client sends GET with the Observe option = 0. If accepted, the server replies 2.xx WITH an Observe option and keeps sending notifications; if it declines, it returns a plain GET response with no Observe option and the client must fall back to polling. — [RFC 7641](https://www.rfc-editor.org/rfc/rfc7641)
- Each notification is a full CoAP response carrying a complete updated representation (not a delta), identified by the Observe option; the Observe value in notifications is a sequence number (lower 24 bits of a strictly increasing counter) for reorder detection. — [RFC 7641](https://www.rfc-editor.org/rfc/rfc7641); [WebSearch summary of RFC 7641](https://datatracker.ietf.org/doc/rfc7641/)
- Cancellation: explicit = GET with same token and Observe = 1; implicit = client rejects the next notification with a Reset (RST); the server also drops the client if a CON notification's final retransmission times out. — [RFC 7641](https://www.rfc-editor.org/rfc/rfc7641)
- CON vs NON is chosen per notification: NON suits predictable/frequently-changing resources, CON suits infrequent changes; an ACK proves the client is alive and still interested. A server sending mostly NON notifications MUST send a CON one at least every 24 h so departed clients are eventually dropped. — [RFC 7641](https://www.rfc-editor.org/rfc/rfc7641)
- Congestion limits: outstanding notifications to a client are capped at NSTART (default 1); NON notifications should average ≤ 1 per RTT, or ≤ 1 per 3 s with no RTT estimate. — [RFC 7641](https://www.rfc-editor.org/rfc/rfc7641)
- Max-Age bounds how long cached state is valid; to re-register the client re-sends a GET with the same token and identical options (except ETag), ideally a random 5–15 s after Max-Age expires; ETag validation allows a 2.03 (Valid) empty-payload refresh. — [RFC 7641](https://www.rfc-editor.org/rfc/rfc7641)
- CON notifications retransmit at increasing intervals until ACKed or timed out; NON notifications are "similar to QoS 0 in MQTT" (no acknowledgement). — [HiveMQ MQTT vs CoAP](https://www.hivemq.com/blog/mqtt-vs-coap-for-iot/)
- Multicast: RFC 7641 itself does NOT cover multicast observation (unicast scope only). CoAP group communication is defined by RFC 7390 (Experimental, 2014); the default "All CoAP Nodes" group is IPv4 224.0.1.187 / IPv6 ff02::fd (link-local), ff05::fd (site-local). CoAP over IP multicast is assumed NOT encrypted, authenticated, or access-controlled. — [RFC 7641 (no multicast)](https://www.rfc-editor.org/rfc/rfc7641); [RFC 7390](https://rfc-editor.org/rfc/rfc7390.html); [arXiv 1803.08179 (group address)](https://arxiv.org/pdf/1803.08179)
- RFC 7390 is being obsoleted by draft-ietf-core-groupcomm-bis (which also updates RFC 7252 and RFC 7641); verify its RFC status before relying on it. — [IETF datatracker: core-groupcomm](https://datatracker.ietf.org/doc/draft-ietf-core-groupcomm/)

### Inferences
- A single-scalar Observe notification (4 B header + ~2 B token + Observe option ~2–3 B + Content-Format ~1 B + 1 B `0xFF` + 4 B payload) ≈ **~14–18 CoAP bytes**, plus 8 B UDP + 20 B IPv4 ≈ ~42–46 B on the wire — no TCP handshake, no standing ACKs. Comparable to MQTT's per-update wire cost but with ~half the transport header (UDP 8 B vs TCP 20 B) and no persistent-connection keepalive traffic.
- Brokerless push fits the peer-to-peer constraint directly: peer A runs a CoAP server exposing a resource per shared slot; peer B registers Observe and is pushed changes. No central box, no single point of failure.
- CoAP multicast could in principle let one peer push a value to all peers in one datagram (efficient for "a few peers"), but Observe is defined for unicast only and multicast CoAP is unsecured and Experimental-status — not a drop-in for reliable shared state.

### Gaps
- No benchmark giving an exact measured byte count for a CoAP Observe notification on ESP32 was found; the ~14–46 B figures above are structural inferences.

---

## Q3. ESP-IDF footprint and maturity: esp-mqtt vs esp-coap on v5.4

### Takeaway
esp-mqtt is a first-party, built-in ESP-IDF component (mature, full MQTT 3.1.1/5.0, all QoS) — it
is the *client* only and still needs an external broker. esp-coap is an Espressif-published
component wrapping libcoap 4.3.5 with full Observe/block-wise/OSCORE/DTLS, "supports all targets,"
but shows low community adoption (1 GitHub star, 0 dependents). Neither publishes concrete
flash/RAM numbers; both pull in a non-trivial new dependency where none exists today.

### Cited Findings
- esp-mqtt (ESP-IDF v5.4 built-in): supports MQTT v5.0 plus 3.1/3.1.1 (`CONFIG_MQTT_PROTOCOL_311`); supports all 3 QoS levels; unacked QoS 1/2 publishes auto-retransmit after `message_retransmit_timeout`, expiring after `CONFIG_MQTT_OUTBOX_EXPIRED_TIMEOUT_MS`. — [ESP-IDF v5.4 ESP-MQTT docs](https://docs.espressif.com/projects/esp-idf/en/v5.4/esp32/api-reference/protocols/mqtt.html)
- esp-mqtt transports: `mqtt://` (TCP, 1883), `mqtts://` (TLS via Mbed TLS, 8883), `ws://` (80), `wss://` (443); keepalive default 120 s with PING at half-interval; LWT via `session.last_will`; retain flag on publish/LWT/received data; custom outbox option (`CONFIG_MQTT_CUSTOM_OUTBOX`). — [ESP-IDF v5.4 ESP-MQTT docs](https://docs.espressif.com/projects/esp-idf/en/v5.4/esp32/api-reference/protocols/mqtt.html)
- esp-mqtt task stack defaults to 6144 bytes (`MQTT_TASK_STACK` = 6*1024 in mqtt_config.h; `CONFIG_MQTT_TASK_STACK_SIZE`, overridable via `task.stack_size`); send/receive buffer defaults to 1024 bytes (`buffer.size`, with separate `out_size`). — [ESP-IDF v4.4.2 MQTT docs](https://docs.espressif.com/projects/esp-idf/en/v4.4.2/api-reference/protocols/mqtt.html); [SourceVu MQTT_TASK_STACK](https://sourcevu.sysprogs.com/espressif/esp-idf/macros/MQTT_TASK_STACK)
- esp-coap component (`espressif/coap`, latest v4.3.5~8): "Constrained Application Protocol (CoAP) C Library," **supports all targets**; protocol support includes RFC 7641 Observe, RFC 7959 block-wise transfer, RFC 8613 OSCORE, RFC 8323 CoAP over TCP/TLS/WebSockets. — [Espressif Component Registry: coap](https://components.espressif.com/components/espressif/coap)
- esp-coap TLS/DTLS backends: OpenSSL, GnuTLS, Mbed TLS (min 2.7.10), wolfSSL, TinyDTLS, with PSK/PKI/RPK; examples support DTLS-PSK, PKI, and server-side OSCORE. Adoption signal: 26 versions, ~239.7k downloads, **1 star, 0 dependents**, latest upload ~2 months before access; archive ~1.24 MB (download size, not flash). — [Espressif Component Registry: coap](https://components.espressif.com/components/espressif/coap)
- esp-coap ships `coap_client` and `coap_server` examples (scaffold via `idf.py create-project-from-example "espressif/coap=...:coap_client"`); the server example serves `/Espressif` and `/.well-known/core`. Version 4.3.5~N naming implies a libcoap 4.3.5 base (inference, not stated). — [Espressif Component Registry: coap examples](https://components.espressif.com/components/espressif/coap/examples/coap_client)
- The ESP-IDF esp-mqtt docs describe where client RAM goes (task stack sized at creation; measure with `uxTaskGetStackHighWaterMark()`; `const` data stays in flash; use `idf.py size` for static-memory reports) but give no component-specific totals. — [ESP-IDF Minimizing RAM Usage](https://docs.espressif.com/projects/esp-idf/en/v5.4.2/esp32/api-guides/performance/ram-usage.html)

### Inferences
- esp-mqtt is the lower-risk, better-supported ESP-IDF integration (first-party, in-tree, widely used), BUT it is only half the solution in a no-cloud LAN — it assumes a broker you must still supply. esp-coap is a complete brokerless solution in one component but carries the maturity risk of very low external adoption and a heavier wrapped-library dependency.
- Rough standing RAM for an esp-mqtt client ≈ 6 KB task stack + ~1 KB (×2 if out_size separate) buffers + TLS (Mbed TLS adds tens of KB if `mqtts://`) — plain-TCP MQTT is the cheaper mode and is adequate on a trusted LAN. CoAP over plain UDP similarly avoids the DTLS/Mbed TLS cost.

### Gaps
- No published flash/RAM/heap footprint figures for either esp-mqtt or esp-coap as built on ESP-IDF v5.4; sizing must be measured on-device (`idf.py size`, high-water-mark). Espressif docs give methodology, not numbers.
- esp-coap page does not explicitly name ESP-IDF v5.4 or ESP32-C6/S3, though "supports all targets" implies both; confirm the exact libcoap base and v5.4 compatibility in the component's manifest before adopting.

---

## Q4. Per-update bytes and latency vs plain HTTP poll; idle cost; PUSH vs POLL

### Takeaway
Both MQTT and CoAP Observe are PUSH (deliver only on change), whereas an HTTP poll is PULL (pays a
full request/response every interval whether or not data changed). For small, frequent updates
CoAP/MQTT are dramatically lighter than HTTP; CoAP tends to the lowest overhead on a clean network,
MQTT close behind at QoS 0, and HTTP is heaviest — but exact byte counts vary by study.

### Cited Findings
- CoAP with non-confirmable messages shows the least overhead when no datagrams are lost, followed by MQTT with QoS 0 (theoretical+experimental overhead model). — [TUM: Comparison of IoT Data Protocol Overhead](https://www.net.in.tum.de/fileadmin/TUM/NET/NET-2018-03-1/NET-2018-03-1_02.pdf) (via WebSearch summary; PDF body not text-extractable)
- For small payloads, CoAP used the least bandwidth, then MQTT, then REST HTTP; as payloads grow, REST HTTP performed best. — [arXiv survey 1804.01747](https://arxiv.org/pdf/1804.01747)
- An ESP32 energy study (INA226 meter; MQTT QoS 0/1/2, CoAP, WebSocket, HTTP) found CoAP performed best, then WebSocket, then MQTT QoS 0 in an intermediate workload; under light workload most protocols showed no significant difference. — [Quartinieri MSc thesis](https://staff.fnwi.uva.nl/a.s.z.belloum/MSctheses/MScthesis_Daniele_Quartinieri.pdf)
- A Contiki/COOJA simulation found HTTP consumes the most power, "unsuitable for communication in the Internet of Things." — [arXiv 2405.07326 Power Evaluation of IoT Application Layer Protocols](https://arxiv.org/pdf/2405.07326)
- In HiveMQ's Wireshark test, MQTT used persistent TCP while CoAP had "no connection to establish or subscription to be sent," and "the overheads for UDP are less than TCP in this simple scenario" (specific byte values were not published on the page). — [HiveMQ MQTT vs CoAP](https://www.hivemq.com/blog/mqtt-vs-coap-for-iot/)

### Inferences
- Per single-scalar update (structural, from Q1/Q2): MQTT QoS 0 ≈ ~23 app bytes + ~40 B TCP/IP ≈ ~60 B; CoAP NON ≈ ~14–18 app bytes + ~28 B UDP/IP ≈ ~45 B; a plain HTTP GET/response poll is hundreds of bytes (request line + headers like Host/User-Agent/Connection + full response headers) regardless of payload — commonly 200–800 B per exchange. CoAP ≈ MQTT ≪ HTTP for tiny messages.
- Idle cost: MQTT pays periodic keepalive PINGREQ/PINGRESP (~2 app bytes each + a TCP segment, every ~Keep Alive/2 = 60 s by default) plus a standing TCP connection kept in both endpoints' socket tables. CoAP Observe idle cost is ~zero on the wire between changes, except a periodic CON notification (RFC 7641 requires one at least every 24 h; practically more often to re-verify liveness) and Max-Age re-registration GETs. HTTP poll's idle cost is the worst: a full round-trip every interval even when nothing changed.
- Latency: both pushes deliver on-change (latency ≈ one network RTT); HTTP poll latency is bounded by the poll interval (mean ≈ interval/2) — the core reason the project's current poll-based `net_remote.c` lags a true push.

### Gaps
- No single source gives a clean, apples-to-apples measured byte table for MQTT vs CoAP vs HTTP on ESP32 for a defined small payload; the TUM paper (best candidate) could not be text-extracted and HiveMQ withheld the numeric table. Byte estimates above are structural inferences.

---

## Q5. Scaling (dozens of points, a few peers) and reliability on lossy Wi-Fi

### Takeaway
MQTT scales to many "points" cheaply as topics over a single broker connection, and offers the
richest reliability toolkit (QoS 1/2 + retained last-value + auto-reconnect + LWT). CoAP scales as
one Observe relationship per resource (so dozens of points = dozens of relationships, or batch into
a composite resource), with reliability via CON retransmission. Under packet loss the ranking can
flip toward MQTT.

### Cited Findings
- Topics are free to add over one MQTT TCP session (one connection, unlimited topics); SUBSCRIBE can carry multiple topic filters in one packet. — [HiveMQ MQTT Packets Guide](https://www.hivemq.com/blog/mqtt-packets-comprehensive-guide/)
- MQTT retained messages give every new/reconnecting subscriber the last-known value immediately — strong for shared-state "current value" semantics. — [HiveMQ MQTT vs CoAP](https://www.hivemq.com/blog/mqtt-vs-coap-for-iot/)
- One ESP32 study reports MQTT saves up to 91% energy compared to CoAP at a 20% loss rate — i.e., results flip toward MQTT under heavy loss (TCP/QoS recovery beats CoAP CON retransmits in that regime). — [SWITS 2020 CoAP vs MQTT on ESP32](https://swits.hotell.kau.se/AnnualSeminars/SWITS%202020/SWITS2020_3.pdf) (via WebSearch summary)
- CoAP reliability is per-message opt-in: CON retransmits with exponential backoff until ACK/timeout; NON does not retransmit. Observe adds NSTART=1 flow control and sequence numbers for reorder detection. — [RFC 7641](https://www.rfc-editor.org/rfc/rfc7641); [HiveMQ MQTT vs CoAP](https://www.hivemq.com/blog/mqtt-vs-coap-for-iot/)
- CoAP has a smaller maximum payload and less reliability than MQTT by default; matching MQTT's capabilities requires more complex CoAP behaviour (e.g. block-wise transfer, CON handling). — [HiveMQ MQTT vs CoAP](https://www.hivemq.com/blog/mqtt-vs-coap-for-iot/)

### Inferences
- For "dozens of points, a handful of peers": MQTT's one-connection-many-topics model is the natural scaler — a peer subscribes to the topics it cares about and the broker fans out. CoAP forces either N Observe relationships (one per slot, each with its own token/state on the server) or a design where each peer exposes one batched resource (e.g. a JSON blob of all its shared slots) that others Observe — fewer relationships but coarser change granularity (any change pushes the whole blob).
- On a trusted home/office LAN with modest loss, CoAP NON is cheapest; where Wi-Fi is lossy or shared-state correctness matters, MQTT QoS 1 + retained is more robust. This matches the project's own experience that live-value freshness and reconnect behaviour dominate (per the WS multi-client/reclaim work in memory).

### Gaps
- SWITS/TUM specifics are from WebSearch summaries; the SWITS "91%" figure should be verified against the original slide deck before quoting as hard.

---

## Q6. Decisive tradeoff — cost of ADDING MQTT/CoAP infrastructure vs reusing what is already on the device

### Takeaway
In this project neither a broker nor a CoAP stack exists, but an HTTP server + WebSocket server +
a working peer read/write path (`net_remote.c`) already do. MQTT's decisive cost is the broker
(a new always-on box or a weak ESP32-hosted broker = new single point of failure); CoAP's decisive
cost is adopting a low-adoption wrapped-libcoap dependency and re-modelling bindings as CoAP
resources/Observe relationships. Both buy true PUSH — which the existing stack can also deliver by
promoting the already-compiled-in WebSocket from poll to push, at near-zero new dependency.

### Cited Findings
- MQTT structurally requires a broker; there is "no CoAP standard broker" — CoAP's client/server roles are dynamic so a device can be both, i.e. brokerless peer-to-peer. — [HiveMQ MQTT vs CoAP](https://www.hivemq.com/blog/mqtt-vs-coap-for-iot/)
- esp-mqtt is a first-party in-tree ESP-IDF client (mature) but client-only; esp-coap is a single brokerless component but with very low external adoption (1 star / 0 dependents) and a ~1.24 MB wrapped library. — [ESP-IDF v5.4 ESP-MQTT docs](https://docs.espressif.com/projects/esp-idf/en/v5.4/esp32/api-reference/protocols/mqtt.html); [Espressif Component Registry: coap](https://components.espressif.com/components/espressif/coap)
- ESP32-hosted MQTT brokers are Arduino-ecosystem (uMQTTBroker/PicoMQTT/TinyMqtt), RAM-bound to roughly single-digit–to–low-tens clients, not ESP-IDF-native. — [uMQTTBroker GitHub](https://github.com/martin-ger/uMQTTBroker); [TinyMqtt GitHub](https://github.com/hsaturn/TinyMqtt); [CNX Software: PicoMQTT](https://www.cnx-software.com/2023/04/18/picomqtt-an-mqtt-client-broker-library-for-esp8266-and-esp32/)

### Inferences
- MQTT dependency cost in THIS context = esp-mqtt client (cheap, in-tree) **+ a broker that does not exist**. The broker is the real cost: a dedicated box breaks the "no extra infrastructure, peer-to-peer" constraint and adds a single point of failure for all peer data; an ESP32 broker is weak, Arduino-oriented, and still a SPOF. MQTT's elegance (topics, retained last-value, QoS) is real but is bought with centralization the project has so far avoided.
- CoAP dependency cost = one new ESP-IDF component (brokerless, fits peer-to-peer and push cleanly, UDP-light) **but** a low-maturity dependency, a new security story (DTLS or nothing on a trusted LAN), and a redesign of the slot-binding model around CoAP resources + Observe lifecycles (registration, Max-Age re-registration, CON liveness).
- Reuse baseline: the device already compiles in `esp_http_server` + WebSocket and already has `net_remote.c` doing HTTP peer read/write by polling (~1 Hz). The lowest-dependency path to PUSH is to keep that stack and make the existing WebSocket push slot changes peer-to-peer (each unit already runs a `/ws` server with multi-client reclaim), rather than introduce a broker (MQTT) or a second protocol stack (CoAP). The standards-based transports add value mainly if interop with third-party MQTT/CoAP tooling is a goal — which the LAN-only, no-cloud, own-peers constraint does not require.

### Gaps
- No external source quantifies "cost of adding a broker" for a specific small LAN; this is an architectural inference grounded in the broker-requirement and ESP32-broker-limit findings above plus the project's existing stack (from MEMORY.md context).
