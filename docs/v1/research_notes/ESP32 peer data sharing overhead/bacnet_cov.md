# BACnet/IP COV (Change-of-Value) Subscriptions as Device-to-Device Live Push + ESP32 Overhead

> Scope note for the report writer: this is the **push / change-driven** peer-data mechanism native to building automation. A subscriber sends one SubscribeCOV per monitored point to the owning server; the server then **pushes** a COVNotification only when the value changes (plus one initial notification). On BACnet/IP this rides UDP (port 47808), so there is **no TCP session to keep alive** — the only idle cost is periodic re-subscribe. The in-house engine in this project already runs a BACnet/IP server with COV-capable AI/AV/BI/BO/BV/AO objects and 16-level priority arrays, so the key marginal question is the cost of adding the **subscriber (client) side**, and whether the server side already emits notifications. Byte counts marked "(derived)" are computed by hand from BACnet APDU encoding rules and cross-checked against the field order in the bacnet-stack encoder — they are not read off a published capture; flag them as estimates.

## How SubscribeCOV works (confirmed vs unconfirmed, lifetime, process id, COV_Increment)

### Takeaway
The subscriber sends a confirmed `SubscribeCOV` request naming a process id, the monitored object, a confirmed/unconfirmed flag, and a lifetime; the server ACKs, sends an initial notification, then pushes a `COV_Notification` on every qualifying change. Confirmed notifications are individually acknowledged (reliable, ~2x the packets); unconfirmed are fire-and-forget (cheaper, lossy). `COV_Increment` is the dead-band that stops analog points from flooding the network.

### Cited Findings
- A `SubscribeCOV` request carries four parameters: **subscriber process identifier**, **monitored object identifier**, an **issue-confirmed-notifications flag**, and a **lifetime** in seconds — [Chipkin SubscribeCOV](https://docs.chipkin.com/protocols/bacnet/services/subscribe-cov/); service defined in Clause 13.14 of ANSI/ASHRAE 135-2024.
- Confirmed vs unconfirmed is chosen **at subscription time** by the flag (VTS "Issue Confirmed Notifications" = 0 for unconfirmed, 1 for confirmed) — [Chipkin VTS COV test article](https://store.chipkin.com/articles/testing-a-bacnet-cov-server-using-vts).
- **Confirmed** notifications require the subscriber to acknowledge each one, letting the sender retry on loss (use when a missed update matters); **unconfirmed** give no acknowledgment and no way for the server to detect an offline/missing subscriber (used for frequently-changing points that tolerate occasional loss) — [Chipkin ConfirmedCOVNotification](https://docs.chipkin.com/protocols/bacnet/services/confirmed-cov-notification/), [Chipkin UnconfirmedCOVNotification](https://docs.chipkin.com/protocols/bacnet/services/unconfirmed-cov-notification/).
- A `ConfirmedCOVNotification` must be answered; if the subscriber has no matching subscription it returns error `UNKNOWN_SUBSCRIPTION` (class SERVICES), and bad value encoding returns `INVALID_DATA_ENCODING`. No response at all is treated as a transport/addressing problem, not a service error — [Chipkin ConfirmedCOVNotification](https://docs.chipkin.com/protocols/bacnet/services/confirmed-cov-notification/).
- **Lifetime**: given in seconds; a value of **zero requests an indefinite subscription with no automatic cancellation**; devices must accept lifetimes up to at least **28,800 s (8 h)**. bacnet-stack docs state COV clients must be able to subscribe with a lifetime in the **1–28,800 s** range — [Chipkin SubscribeCOV](https://docs.chipkin.com/protocols/bacnet/services/subscribe-cov/).
- **Cancellation**: omitting *both* the confirmed flag and the lifetime turns a SubscribeCOV into a cancellation of that subscription — [Chipkin SubscribeCOV](https://docs.chipkin.com/protocols/bacnet/services/subscribe-cov/).
- **Process id / handle**: a client-allocated handle; changing it makes an otherwise identical subscription unique, so one client can hold multiple subscriptions to the same object. A subscriber-process-id of **zero** in a notification marks it as "unsubscribed" — [Chipkin COV article](https://store.chipkin.com/articles/bacnet-cov-change-of-value), [Chipkin UnconfirmedCOVNotification](https://docs.chipkin.com/protocols/bacnet/services/unconfirmed-cov-notification/).
- **COV_Increment**: for analog/loop/pulse objects a notification fires only when Present_Value changes by at least the increment; for REAL properties the increment may be supplied in the subscription or taken from the object's native `COV_Increment`. Binary, life-safety and multistate objects fire on **any** change to Present_Value — [Chipkin COV article](https://store.chipkin.com/articles/bacnet-cov-change-of-value).
- An increment too low floods the network; too high misses real changes — the increment is the primary tuning knob for analog chatter — [SE/Niagara COV vs polling KB summary](https://docs.chipkin.com/protocols/bacnet/cov/).

### Inferences
- For peer-to-peer telemetry between two of the project's own controllers on a quiet LAN, **unconfirmed** COV is the natural default (no ACK overhead, no retry state machine); use confirmed only for a handful of critical setpoints where a dropped update would be unsafe.
- Because confirmed notifications need per-notification invoke-id tracking, a timeout, and retry, the subscriber-side code is materially simpler if the project standardizes on unconfirmed.

### Gaps
- Exact octet layout / context-tag numbers are normative in ASHRAE 135 clauses 13.6/13.7/13.14, which were not read directly (paywalled); encoding below is reconstructed from the bacnet-stack encoder and standard BACnet tag rules.

## Per-update wire overhead (packet size, idle cost)

### Takeaway
A single Unconfirmed-COV-Notification carrying Present_Value + Status_Flags is a **~35-byte APDU / ~41-byte UDP payload / ~83-byte Ethernet frame** (derived). Because BACnet/IP is connectionless UDP, idle cost is essentially **zero** — no keepalives, only an occasional re-subscribe handshake (~110 bytes on the wire per point per lifetime period).

### Cited Findings (structure) + derived byte counts
- bacnet-stack's `cov_notify_encode_apdu` encodes the notification body as context tags **[0] subscriberProcessIdentifier (unsigned), [1] initiatingDeviceIdentifier (object id, type Device), [2] monitoredObjectIdentifier (object id), [3] timeRemaining (unsigned), [4] listOfValues** (opening tag 4 … closing tag 4). The list helper fills exactly two entries: **PROP_PRESENT_VALUE** then **PROP_STATUS_FLAGS** (a 4-bit bitstring: IN_ALARM, FAULT, OVERRIDDEN, OUT_OF_SERVICE) — [bacnet-stack src/bacnet/cov.c](https://github.com/bacnet-stack/bacnet-stack/blob/master/src/bacnet/cov.c).
- `ucov_notify_encode_apdu` prefixes byte0 `PDU_TYPE_UNCONFIRMED_SERVICE_REQUEST` (0x10) + byte1 `SERVICE_UNCONFIRMED_COV_NOTIFICATION` (0x02); `ccov_notify_encode_apdu` uses a 4-byte confirmed header (PDU type, max-segs/max-apdu, invoke_id, `SERVICE_CONFIRMED_COV_NOTIFICATION`); `cov_subscribe_encode_apdu` encodes tags [0] procId, [1] monitoredObjectId, [2] issueConfirmedNotifications, [3] lifetime, with tags 2/3 omitted on a cancel — [bacnet-stack src/bacnet/cov.c](https://github.com/bacnet-stack/bacnet-stack/blob/master/src/bacnet/cov.c).
- A SubscribeCOV request against an Analog Input returns a **SimpleACK (service 0x05)** and is then followed by an **UnconfirmedCOVNotification (service 0x02)** — observed order confirmed in a live packet-level study — [HackerNoon BACnet/IP packet study](https://hackernoon.com/bacnetip-a-packet-level-study-of-objects-priority-arrays-and-event-services).
- BACnet/IP transport port is **UDP 47808**; BACnet/SC would use TCP 47809 (not relevant here) — [HackerNoon packet study](https://hackernoon.com/bacnetip-a-packet-level-study-of-objects-priority-arrays-and-event-services).

**Derived byte budget (analog point, Present_Value REAL + Status_Flags), computed from the tag structure above:**
- APDU header 2 B (unconfirmed) · [0] procId 2 B · [1] initDeviceId 5 B · [2] monitoredObjId 5 B · [3] timeRemaining 3 B · [4] listOfValues 18 B (open/close 2 B + present-value entry ≈9 B {propId 2 B + value-wrap 7 B for a 4-byte REAL} + status-flags entry ≈7 B {propId 2 B + 3-byte bitstring wrapped 5 B}) → **APDU ≈ 35 B**.
- NPDU (no routing) = 2 B; BVLL Original-Unicast-NPDU (0x81 0x0A + 2-byte length) = 4 B → **UDP payload ≈ 41 B**.
- + UDP 8 B + IPv4 20 B + Ethernet 14 B → **wire frame ≈ 83 B** (binary/enumerated points are a few bytes smaller).
- SubscribeCOV request ≈ **15-B APDU / ~21-B payload / ~63-B frame**; its SimpleACK ≈ **3-B APDU / ~9-B payload / ~51-B frame** (derived from the same encoding rules). Confirmed-COV-Notification ≈ 37-B APDU plus a return SimpleACK (~9-B payload), i.e. roughly double the packets of the unconfirmed case.

### Inferences
- **Idle cost is dominated by re-subscribe, not keepalive.** With a lifetime of 28,800 s and re-subscribing at ~half-lifetime, a point costs ~110 B (request+ACK) every ~4 h → effectively 0 traffic. Even at Niagara's conservative 15-min lifetime, 30 points re-subscribing every ~7 min ≈ 30 × 110 B / 420 s ≈ **~8 B/s aggregate** — negligible versus a polled read loop.
- For slow/rarely-changing signals, change-driven push means **near-zero steady-state traffic**; traffic appears only on actual changes, so the LAN load tracks process activity, not point count.
- Unconfirmed notifications are single unicast UDP datagrams well under one Ethernet MTU, so no fragmentation and no segmentation concerns for a Present_Value + Status_Flags payload.

### Gaps
- No published byte-exact capture of an UnconfirmedCOVNotification was located; the ~35/41/83-byte figures are hand-derived. A 2-minute Wireshark capture (filter `bacapp.unconfirmed_service == 2`) on the real engine would confirm them — [Wireshark BACnet filter note](https://community.se.com/t5/Building-Automation-Knowledge/BACnet-MSTP-Wireshark-capture-decoding/ta-p/4150).

## Subscription lifetime, resubscribe, reboot, and how many a small server can hold

### Takeaway
Subscriptions are soft state that **expire** unless refreshed, and are **lost on server reboot**, so the subscriber must re-subscribe periodically and after detecting a peer restart. A mature embedded stack (bacnet-stack) defaults to **128 subscriptions / 16 distinct subscriber addresses**, but the standard floor is only ~5 and real devices vary widely; RAM per subscription is on the order of tens of bytes.

### Cited Findings
- Clients should **re-subscribe periodically** to keep a subscription alive; **subscriptions may be lost on device reset**, and re-subscription frequency is vendor-dependent (some systems don't re-subscribe at all) — [Chipkin COV article](https://store.chipkin.com/articles/bacnet-cov-change-of-value).
- **Niagara default COV subscription lifetime = 15 minutes**, after which Niagara re-subscribes; Niagara tries COV where the device supports it and **falls back to polling** if the subscription fails — [Siemens/Niagara COV & polling tuning docs](https://mybuilding.siemens.com/d036861342594/help/engineeringhelp/en-US/22302732171.html).
- `timeRemaining = 0` in a notification means the subscription never auto-expires (indefinite lifetime) — [Chipkin ConfirmedCOVNotification](https://docs.chipkin.com/protocols/bacnet/services/confirmed-cov-notification/).
- The Device object's **Active_COV_Subscriptions** property is a network-visible list; an entry is added on each successful SubscribeCOV/SubscribeCOVProperty and removed on cancellation/expiry — [OPC Foundation BACnet Active_COV_Subscriptions](https://reference.opcfoundation.org/specs/OPC-30030/7.3.3.29).
- **Minimum capacity (interpretation, not core spec):** a device supporting DS-COV-B shall support a single subscription per COV-capable object, and if fewer than 5 such objects exist, **at least 5 subscriptions** total — [ASHRAE interpretation IC135-2016-16](https://www.ashrae.org/File%20Library/Technical%20Resources/Standards%20and%20Guidelines/Standards%20Intepretations/IC135-2016-16.pdf).
- BACnet has **no way to advertise a subscription limit**; a device simply refuses further subscriptions once full. When out of slots, the error is `NO_SPACE_TO_ADD_LIST_ELEMENT` (or `ERROR_CLASS_RESOURCES`), and the fix is to cancel unused subscriptions — [Beckhoff BACnet COV notes](https://infosys.beckhoff.com/content/1033/tf8020_bacnetrev14/12319403659.html), [Chipkin COV article](https://store.chipkin.com/articles/bacnet-cov-change-of-value).
- Other clients (e.g. a BMS/supervisor) also consume COV slots, which may cause a device to run out — budget headroom for them — [Beckhoff BACnet COV notes](https://infosys.beckhoff.com/content/1033/tf8020_bacnetrev14/12319403659.html).
- bacnet-stack server handler (`h_cov.c`) defaults: **`MAX_COV_SUBSCRIPTIONS` = 128**, **`MAX_COV_ADDRESSES` = 16** (distinct subscriber addresses), **`MAX_COV_PROPERTIES` = 2** (sizes the notification value list). Subscriptions are individually `calloc`'d and freed on expiry/cancel; the 16-entry address table is static. A full list fails a subscribe with `ERROR_CLASS_RESOURCES` — [bacnet-stack src/bacnet/basic/service/h_cov.c](https://github.com/bacnet-stack/bacnet-stack/blob/master/src/bacnet/basic/service/h_cov.c).

### Inferences
- **RAM per server-side subscription (bacnet-stack, derived from struct `BACNET_COV_HANDLER_SUBSCRIPTION`):** flags bitfield + `last_present_value` float (4 B) + `last_status_flags` bitstring (~16 B) + `dest_index` (4 B) + `invokeID` (1 B) + `subscriberProcessIdentifier` (4 B) + `lifetime` (4 B) + `monitoredObjectIdentifier` (~8 B) ≈ **~45–56 B**, plus keylist-node + allocator overhead (~16–32 B) → call it **~60–90 B each**. The static address table is ~16 × ~20 B ≈ **~320 B** fixed. So 128 subscriptions ≈ **~8–12 KB** worst-case — trivial for a 512 KB C6 / PSRAM-S3, but the project should cap it far lower (dozens) for its own peer use.
- **On reboot the subscription table is volatile** (calloc'd, not in NVS), so after a peer restart its clients see notifications simply stop. The subscriber side must (a) re-subscribe before lifetime expiry and (b) detect peer restart (I-Am after reboot, or notification silence past an expected interval) and re-subscribe immediately — otherwise data goes silently stale.
- A short lifetime (e.g. 5–15 min) bounds how long a crashed/removed subscriber can pin server RAM; an indefinite (0) lifetime leaks a slot until explicitly cancelled. Prefer finite lifetimes for the project's peers.

### Gaps
- No measured per-subscription byte figure for an ESP32 build was found; the ~60–90 B estimate is derived from the struct, not from a `size`/heap measurement.

## Scaling: one subscription per property vs dozens of points and a few peers

### Takeaway
COV is **one subscription per monitored object/property**, so dozens of points = dozens of subscriptions, but each notification is tiny and change-driven, so aggregate traffic for slow signals is near zero and scales with change rate, not point count. A "few peers × dozens of points" load (order 10²) sits comfortably under bacnet-stack's 128-subscription default.

### Cited Findings
- COV sends traffic **only on change**, whereas polling sends on every interval; polled latency can be up to one full poll interval — COV both reduces traffic and improves responsiveness for infrequently-changing points — [Chipkin BACnet COV KB](https://docs.chipkin.com/protocols/bacnet/cov/).
- Each COV subscription "adds load to the client queue," though COV is typically more efficient than polling — [SE/Niagara community note](https://docs.chipkin.com/protocols/bacnet/cov/).
- One unverified blog claims **30–60% CPU reduction** on a JACE supervisor from using COV instead of polling — treat as an unsourced estimate, not a benchmark — [Niagara vs proprietary BAS blog](https://industrialmonitordirect.com/blogs/knowledgebase/building-automation-systems-compared-niagara-vs-proprietary-bas).
- SubscribeCOVProperty / SubscribeCOVPropertyMultiple and COVNotificationMultiple exist to batch *multiple properties/objects* into one subscription/notification, reducing per-point subscription count — [Chipkin SubscribeCOVProperty](https://docs.chipkin.com/protocols/bacnet/services/subscribe-cov-property/), [Chipkin COV-Multiple](https://docs.chipkin.com/protocols/bacnet/services/confirmed-cov-notification-multiple/).

### Inferences
- For **"dozens of points, a few peers"** (the project's stated target), plain SubscribeCOV (one per point) is adequate: e.g. 3 peers × 20 points = 60 subscriptions, well within 128. Each peer's server also needs ≥ that many free slots *plus* headroom for any BMS/supervisor.
- COV scales badly only in the pathological case: many fast-changing analog points with a too-small COV_Increment → notification storms. For a control engine exchanging setpoints and slow sensor values, change rates are low, so steady-state traffic ≈ 0 between changes.
- If point counts grow or many properties per object are needed, SubscribeCOVPropertyMultiple collapses N subscriptions into 1 — but it is an *optional*, less-widely-implemented service and adds encoder/decoder complexity; not worth it at the dozens-of-points scale.

### Gaps
- No hard bandwidth benchmark (bytes/s for N COV points at a given change rate) was found in sources; the near-zero-idle claim follows from the push model and the derived packet size, not a published measurement.

## Implementation reality on ESP32 (bacnet-stack support, footprint, adding the client side, gotchas)

### Takeaway
Steve Karg's bacnet-stack ships a working **COV server** (SubscribeCOV + Confirmed/Unconfirmed notification emit) and the encode/decode for both directions, but historically **no ready-made SubscribeCOV *client* demo** — so adding the subscriber side is custom app code (send SubscribeCOV, run resubscribe timers, handle the inbound notification). For the project's own in-house stack that already serves COV-capable objects, the marginal work is almost entirely on the client/subscriber half.

### Cited Findings
- bacnet-stack's feature table marks **Subscribe COV = supported** (DS-COV-B server), while **Subscribe COV Property = not supported** in the mainline — [bacnet-stack SourceForge activity/feature list](https://sourceforge.net/p/bacnet/activity), [Chipkin note on stack COV support](https://store.chipkin.com/services/stacks/bacnet-stack).
- The demo **server** handles SubscribeCOV (not SubscribeCOVProperty) for demo objects; historically there was **no demo client for SubscribeCOV** — the subscriber side is left to the integrator — [bacnet-developers mailing list](https://sourceforge.net/p/bacnet/mailman/message/18784906).
- COV encode/decode lives in `src/bacnet/cov.c` and the server FSM in `src/bacnet/basic/service/h_cov.c`; defaults `MAX_COV_SUBSCRIPTIONS 128`, `MAX_COV_ADDRESSES 16`, `MAX_COV_PROPERTIES 2` are overridable via a custom config header — [bacnet-stack cov.c](https://github.com/bacnet-stack/bacnet-stack/blob/master/src/bacnet/cov.c), [h_cov.c](https://github.com/bacnet-stack/bacnet-stack/blob/master/src/bacnet/basic/service/h_cov.c).
- bacnet-stack's `src/bacnet/config.h` defaults are "sized for OS-based applications with plenty of RAM"; tiny-RAM builds are tuned via a custom `bacnet-config.h`/port defines — [bacnet-stack support thread](https://sourceforge.net/p/bacnet/support-requests/23).
- An ESP32 example existed and had a **DRAM overflow bug (~276 KB over)** reported in 2020; the port was later reworked to PlatformIO with CI, so the old figure likely no longer applies — [bacnet-stack SourceForge activity](https://sourceforge.net/p/bacnet/activity). A community ESP32 BACnet *server* demo exists — [hackster.io ESP32 BACnet server](https://www.hackster.io/hartmut-wendt/simple-bacnet-server-with-esp32-434059).
- A server sending *subscribed* UnconfirmedCOV notifications must send them as **unicast to the subscriber's address** (not broadcast) — [ASHRAE interpretation (unicast requirement), via bacnet-developers list](https://sourceforge.net/p/bacnet/mailman/message/18784906).

### Inferences / implementation gotchas
- **Marginal cost = the subscriber half.** The engine already emits COV (server side) for its COV-capable objects, so a peer can already subscribe to it today. To *consume* a peer's points the engine must add: (1) build+send a SubscribeCOV APDU (~15-B APDU) per remote point; (2) a per-subscription resubscribe timer (re-send before lifetime/2); (3) an inbound handler for Unconfirmed/Confirmed-COV-Notification that decodes tags [0]-[4] and writes the value into the local mirror object; (4) for confirmed, return a SimpleACK and track invoke-ids. This is a bounded addition — a few hundred lines — reusing the stack's existing `cov.c` encode/decode.
- **Discovery:** the subscriber needs the peer's Device Object Identifier and BACnet address. Either do **Who-Is / I-Am** (broadcast, BVLC Original-Broadcast-NPDU on 47808) to resolve device-instance → IP, or configure peer IPs statically (the project already has an mDNS `_espengine._tcp` + manual-peer list for its HTTP peer path, which can seed the BACnet address directly and avoid broadcast discovery).
- **Broadcast/BVLC:** Who-Is and unsubscribed UnconfirmedCOV broadcasts use BVLC broadcast; subscribed notifications are **unicast**. On a single L2 subnet this "just works"; across subnets you'd need a BBMD/foreign-device registration — out of scope for a flat LAN but worth noting.
- **Dual role (serve + subscribe) on one device:** the engine becomes both a COV server (already) and a COV client simultaneously. Both share the one UDP/47808 socket and the APDU dispatcher; the inbound path must route Confirmed-COV-Notification / Unconfirmed-COV-Notification service choices to the *client* notification handler while SubscribeCOV requests still hit the *server* handler. Invoke-id spaces for outbound confirmed requests (SubscribeCOV, and ACKing inbound confirmed notifications) must not collide with the server's.
- **Reboot resilience:** on this project's engine a reboot clears both its served subscriptions (peers must re-subscribe) and its own client subscriptions (it must re-subscribe to peers). Pair COV with the engine's existing I-Am/discovery so a peer restart triggers immediate re-subscribe rather than waiting a full lifetime.
- **COV vs the project's current HTTP peer path:** COV is the BAS-standard, interoperable push (any BACnet supervisor/controller can both feed and consume it) and is idle-cheap; the trade is added APDU client code, discovery, and resubscribe bookkeeping versus the already-built ~1 Hz HTTP `peerSlotval`/`peerWrite` poll. COV wins on idle traffic and standards-interop; the HTTP path wins on simplicity and already-working cross-origin browser integration.

### Gaps
- No measured flash/RAM delta for enabling COV client on an ESP-IDF build was found; the "few hundred lines / ~8–12 KB for 128 subs" figures are derived, not benchmarked. A `idf.py size-components` before/after would quantify it.
- Whether the project's *in-house* server already emits notifications on change (vs merely accepting SubscribeCOV) is a code question for the repo, not answerable from external sources.

## Latency

### Takeaway
COV is push, so a notification propagates in roughly **one network round-trip's worth of latency** after the value crosses its change threshold — not bounded by any poll interval. On a quiet LAN that is sub-millisecond-to-few-milliseconds plus the server's internal scan/COV-check cadence.

### Cited Findings
- COV "improves responsiveness" and avoids the up-to-one-poll-interval lag of polling because the server sends immediately on change rather than waiting to be asked — [Chipkin BACnet COV KB](https://docs.chipkin.com/protocols/bacnet/cov/); polled latency "can be up to one full poll interval" — [SE/Niagara COV & polling docs](https://mybuilding.siemens.com/d036861342594/help/engineeringhelp/en-US/22302732171.html).

### Inferences
- End-to-end COV latency ≈ (time for the server to notice the change in its scan loop, i.e. up to one scan period — ~50 ms in this engine) + UDP transmit + LAN propagation (sub-ms on a switched LAN) + subscriber processing. For a change-driven setpoint this is typically **tens of milliseconds**, versus a polled path bounded by the poll interval (often 1–15 s in BAS practice).
- Unconfirmed COV has lower latency than confirmed (no ACK round-trip gating the next step), but confirmed adds reliability; for low-latency telemetry prefer unconfirmed.

### Gaps
- No source gives a numeric COV-notification latency measurement; the tens-of-ms figure is inferred from the push model plus the engine's known ~50 ms scan period.
