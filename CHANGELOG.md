# Changelog

All notable changes to **ESP_Engine**. Versions follow the firmware
`ESP_ENGINE_VERSION` (surfaced in `/api/meta`, the UI header, and backups).

## [2.0.0] — 2026-12-24

### Added
- **AI_wiresheet.** Describe an application or a change in the wiresheet page; the AI's
  answer is checked and simulated in the browser and goes live. For a vague request it
  first gives the I/O list and the choices to make. On by default for the
  ESP32-S3, `-DAI_WIRESHEET=ON` elsewhere. See `agent/README.md`.
- **Live program update**: `POST /api/program?keep=1[&rev=N]` changes the running program
  without a restart. Unchanged objects keep their timers, PID state and outputs; an output
  that nothing drives any more is switched off. `/api/program` now carries `rev`; a stale
  `rev` gets 409.
- **Links go around objects** on the wiresheet (`main/route.js`).
- **Board points** `UniversalInput`, `UniversalContact`, `BoardAnalogOutput` and
  `BoardBinaryOutput` (16 UI, 8 AO, 8 DO) in AI_wiresheet builds, with typed-in readings
  until the board exists, and BACnet AI 0-15, BI 0-15 and AO 0-7 to match.

### Changed
- The web page is stored and sent gzipped, which frees more than 100 KB of flash.

## [1.8.3] — 2026-12-13

### Added
- **Formula object: 4th input `W` + four tunable constants `a`–`d`.** The Formula block
  now evaluates `out = f(X, Y, Z, W)` — a fourth wired input — and exposes four
  property-panel-tunable float constants `a`, `b`, `c`, `d` usable anywhere in the
  expression. Params are substituted at compile time (editing one recompiles the
  formula), so reset breakpoints, gains, and scale factors can be retuned from the panel
  without editing the expression text. Backward compatible: existing Formula programs
  load unchanged, with `W` and `a`–`d` defaulting to `0`. Shared firmware change —
  applies to all three ESP targets (C6 / WROOM / S3) and the Windows soft-controller.
  (`main/expr.*`, `main/objects.c`, `main/engine.*`, `main/app.js`.)
- **Configurable BACnet engineering `Units` per analog point.** `AnalogInput`,
  `AnalogOutput` and `BACnetAV` gain a `units` config slot — a grouped dropdown of common
  HVAC / chiller / BMS units in **metric and imperial** (°C/°F, kPa/psi, in. w.c.,
  L/s / CFM / GPM, m³/h, kW / BTU/hr / tons refrigeration, %RH, RPM, Hz, …). The selected
  ASHRAE 135 enum flows to the point's BACnet `Units` property (117), so a BMS reads the
  correct engineering unit instead of the previously hardcoded °C. Persists with the
  program and defaults to degrees-Celsius, so existing programs are unchanged;
  configured in the UI and read-only over BACnet. Shared firmware change — all three ESP
  targets (C6 / WROOM / S3) and the Windows soft-controller.
  (`components/bacnet/bacnet_objects.*`, `main/bacnet_bridge.*`, `main/objects.c`,
  `main/app.js`.)

### Docs
- New **`docs/FORMULA_GUIDE.md`** — in-depth Formula guide: every operator and function
  with worked examples, the safety guards and limits, common idioms, and an
  HVAC/chiller/BMS formula library. Covers the new `W` input and tunable params `a`–`d`.
- **`docs/OBJECT_GUIDE.md`** Formula section updated for `W` and `a`–`d`; the AI/AO/AV
  slot tables gain the `units` row plus a BACnet Units note.
- **`docs/PICS.md`** notes that `Units` is operator-configurable per analog object
  (still readable, not writable over BACnet).

## [1.8.2] — 2026-12-13

BACnet conformance fixes plus Windows-port scan-timing, hardening, and code-signing
work. Unlike 1.8.1, the BACnet fixes are in **shared** firmware sources, so this is a
real firmware release for **all three ESP targets (C6 / WROOM / S3)** as well as the
Windows soft-controller.

### Fixed
- **BACnet `Active_COV_Subscriptions`** (Device property 152) is now implemented. The
  device executes SubscribeCOV but previously did not expose the subscriptions list;
  a ReadProperty of 152 (and RPM `all`/`required`, and the Property_List) now returns
  each active subscription — recipient (as a BACnet/IP address), subscriber process
  id, monitored object + Present_Value, confirmed flag, time remaining, and the COV
  increment for analog points. Closes a B-ASC / Protocol-Revision-23 gap.
- **BACnet `Protocol_Object_Types_Supported`** no longer advertises Multistate
  Input/Output/Value. The device contains no multistate objects and offers no
  CreateObject, so the bit string is now AI/AO/AV/BI/BO/BV + Device only — it no
  longer overstates what the device can contain.

### Changed
- **Windows soft-controller scan timing.** The port now raises the Windows timer
  resolution (`timeBeginPeriod(1)`), so Sleep-based scan pacing jitter drops from
  ~±38 ms (Windows' ~15.6 ms default scheduler tick) to ~±3 ms, matching the ESP
  1 kHz FreeRTOS tick. Object math already used the nominal `dt`, so computed values
  were never affected — this only tightens real-time cadence and lets the Windows
  build honor sub-16 ms scan periods.
- **Windows port pin validation** now accepts the **union** of every ESP chip's
  GPIO/ADC pins (guarded, host-only), so a backup taken on any board (C6, WROOM, or
  S3) restores on the Windows build. The three ESP builds remain byte-identical.

### Added
- **Windows code-signing toolkit** (`port/win/sign/`): sign `web_engine.exe` with a
  self-signed Authenticode certificate so it runs without the "unknown publisher"
  prompt on machines that trust the cert — a public cert, a per-machine trust-install
  script, a re-sign script, and a README. Self-signed trust is per-machine and does
  **not** grant Microsoft SmartScreen reputation (a copy that still carries
  Mark-of-the-Web can still prompt); that needs an EV CA certificate.

### Security
- Hardening of the native Windows code (loopback-default bind and CSPRNG token were
  already in place): accepted-socket send/receive timeouts (slow-loris), snprintf
  truncation and `size_t` underflow guards, a 2 MB cap on buffered HTTP-client peer
  responses, a WebSocket ping→pong echo cap, and an NVS entry-size cap. These are
  Windows-port-only; the ESP firmware is unaffected.

### Notes
- Verified: clean 3-chip IDF v5.4.4 regression build (C6 at 4% flash free), a host
  APDU encode/decode harness, and a live `SubscribeCOV → ReadProperty(152, 96) →
  cancel` exchange over UDP on the physical C6, S3, and the Windows soft-controller.

## [1.8.1] — 2026-12-13

A **Windows-only** release: a native **Windows 11 (x64) soft-controller**. The ESP32
firmware is unchanged from 1.8.0 — the C6 / WROOM / S3 targets are **not** rebuilt or
reflashed for 1.8.1 and remain on 1.8.0. The exact control engine, browser
wiresheet/dashboard, BACnet/IP server and peer data-sharing from the ESP32 firmware,
compiled to a Windows console executable (`ESP_Engine.exe`). The device sources in
`main/` and `components/` are **unchanged** — a shim layer under `port/win/` maps the
ESP-IDF / FreeRTOS APIs onto Win32 / Winsock, so the port and all three ESP32 targets
build from one tree.

### Added
- **`port/win/` Windows port.** Builds with MinGW-w64 GCC (no admin rights, no
  ESP-IDF) via `cmake -S port/win -B build -G Ninja && ninja -C build web_engine`.
  GPIO / ADC / WS2812 are simulated in software (`hwsim.c`) and Wi-Fi is a stub (the
  port uses the host's existing network).
  - **Control engine** — the real `engine.c` / `objects.c` / `expr.c` scan loop, all
    object types (Formula included), link resolution, and NVS persistence backed by a
    file store at `%LOCALAPPDATA%\ESP_Engine\nvs.dat`. Same IEEE-754 single-precision
    results as the device.
  - **Web UI** — the full wiresheet + operator dashboard over a hand-written Winsock
    HTTP/1.1 + WebSocket server (no third-party / GPL network code, no build-time
    download).
  - **BACnet/IP server** — the real stack (`main/bacnet_bridge.c` + `components/bacnet`)
    over Winsock UDP 47808 (ReadProperty / WriteProperty / RPM / COV, commandable
    AO/AV/BO/BV). Starts when the program contains an enabled `BACnetServer` object.
  - **Peer data-sharing** — the real `main/net_remote.c` with native Winsock HTTP and
    RFC 6455 WebSocket clients; RemoteInput / RemoteOutput objects and dashboard peer
    binds work cross-device. mDNS auto-discovery is not ported — add peers by IP.
- **Command-line options** (`ESP_Engine.exe [options]`):
  - `--port N` — HTTP/WebSocket listen port (default **8080**).
  - `--bind loopback|any|<ipv4>` — listen address. Default **loopback** (127.0.0.1
    only, so Windows Firewall never prompts); **any** opens the UI to the LAN and
    enables cross-device peer sharing; or bind a specific interface.
  - `--help`.
- **Console** — a stdin REPL (`help`, `ver`, `stat`, `prog`, `live`, `exec`, `peers`,
  `scan [ms]`, `quit`) standing in for the device's UART console.

### Notes
- `ESP_ENGINE_VERSION` → `1.8.1` is the **only** change to shared firmware sources; a
  C6 / WROOM / S3 build is otherwise byte-for-byte 1.8.0 (and those targets are not
  released for 1.8.1 — they stay on the 1.8.0 firmware).
- Build, run and packaging details are in **`port/win/README.md`**.

## [1.8.0] — 2026-12-12

A new **Formula** control object: type a math expression over three float inputs and
get a float output, re-evaluated only when an input changes.

### Added
- **Formula object** (Control). Three float inputs `X`, `Y`, `Z` → one float `out`,
  computed from an expression you type in the property panel's **formula** field
  (e.g. `X*Y + Z`, `clamp(X,0,100)`, `if(X>Y,X,Y)`, `X*9/5+32`, `sqrt(X*X+Y*Y)`). The
  expression is **compiled once** to a compact token program (a tiny shunting-yard
  compiler → RPN, evaluated by a fixed-depth stack VM — the scan never re-parses
  text) and is **re-evaluated only when `X`, `Y`, or `Z` changes**, so an idle Formula
  costs about three float comparisons per scan; a recompute is a few µs on the
  FPU-equipped S3/WROOM and low-tens-of-µs on the soft-float C6.
  - Operators `+ - * / % ^` and unary `-`; comparisons `< > <= >= == !=` (→ 1/0);
    functions `abs sqrt sin cos tan asin acos atan exp ln log10 floor ceil round sign`
    (1-arg), `min max pow atan2 mod` (2-arg), `clamp(v,lo,hi)` and `if(c,a,b)` (3-arg);
    constants `pi`, `e`. Variables are case-insensitive; trig is in radians.
  - **Limit guards** so a formula can never fault the scan: `÷0` and `mod 0` → `0`,
    `sqrt(<0)` → `0`, `asin`/`acos` clamp to `[-1,1]`, and domain errors (`ln`/`log10`
    of `≤0`, negative base to a fractional power) resolve to NaN, which the existing
    scan-level backstop forces to `0`. Bounds: ≤128 chars, ≤64 tokens, nesting ≤24.
  - **Live editing:** `POST /api/expr {id, expr}` recompiles the expression on the
    running program with no reprogram and persists it; an invalid expression is
    rejected with the **column** of the error. The expression round-trips through
    `/api/program` and survives reboot (NVS).
- New firmware module `main/expr.c` / `expr.h` (the expression compiler + evaluator),
  and `ENG.setExpr(id, expr)` on the dashboard bridge.

### Notes
- The C6 app partition is now **~4% free** — the Formula object pulls in `libm` (and
  soft-float on the FPU-less C6). The S3/WROOM targets keep ~15–16% free.

## [1.7.2] — 2026-12-12

BACnet Change-of-Value (COV). A client can now **subscribe** to a point and get
**pushed notifications** when it changes, instead of polling ReadProperty — the
**DS-COV-B** building block. Plus a correctness fix to the priority enable gates and
a round of robustness hardening on the BACnet and peer-sharing paths.

### Added
- **BACnet COV (DS-COV-B).** `SubscribeCOV` (confirmed service 5) is now executed and
  the device initiates `UnconfirmedCOVNotification` (service 2): an initial
  notification on subscribe, then one on every significant change — for analog points
  `|new − last| ≥ COV_Increment`, for binary any change, plus any `Status_Flags`
  change — with `timeRemaining` counting down. A subscription's lifetime is honoured
  and **capped at 24 h** (a 0/absent lifetime becomes 1 h) so the fixed 16-slot table
  can't be held forever; an explicit cancellation (a SubscribeCOV with no
  confirmed/lifetime fields) drops it. Up to **16 concurrent subscriptions**.
  Change detection is **event-driven at the control-scan rate** — a point that moves
  is reported within about one scan (~50 ms), not on a slow poll — and runs on the
  network core, off the real-time scan, doing no work while nothing changes.
- **`COV_Increment` property (22)** on Analog Input/Output/Value — a writable REAL
  (default **0.1**, rejects negatives) that sets the analog significant-change
  threshold, readable and settable over BACnet (ReadProperty / WriteProperty).
- **`Protocol_Services_Supported`** now advertises `subscribeCOV(5)` and
  `unconfirmedCOVNotification(28)`; the PICS gains the **DS-COV-B** BIBB.

A client that requests *confirmed* notifications is still sent *unconfirmed* ones
(interoperable for a B-ASC); confirmed-notification delivery is a possible later
addition.

### Changed
- **Priority enable gates now always gate.** A commandable object (`BinaryOutput`,
  `AnalogOutput`, `BACnetAV`, `BACnetBV`) drives priority P only when its input `inP`
  is wired **and** its enable `enP` is true — `active(P) = inP wired AND enP` — with
  `enP` honoured whether wired or left at its property literal. The gates now
  **default true**, so wiring an input still commands as before. **Migration:** the
  previous rule let a wired input command when `enP` was left *unwired*; a restored
  backup that stored an `enP` of **false** will now relinquish that priority instead
  of commanding it. Re-save such a program (or set the enable true) to restore the
  intended behaviour.

### Fixed
- **BACnet error class on password failure.** A DCC / ReinitializeDevice rejected for
  a bad device-management password now returns the ASHRAE-correct **SECURITY (4)**
  error class (was mis-numbered 3).
- **COV_Increment write validation.** A WriteProperty carrying a REAL of the wrong
  length is rejected (invalid-datatype) rather than decoded defensively.
- **Peer live-stream robustness.** The peer-WebSocket frame reassembler guards its
  size check against integer overflow on a malformed length, and the dashboard
  peer-subscription `/ws` re-emit buffer was widened to cover its worst-case entry.
- **`/api/status` reports the real chip.** The `model` field was hardcoded
  `"ESP32-C6"` on every target; it now reflects the build target
  (`esp32c6` / `esp32` / `esp32s3`), matching the `chip` field in `/api/meta`.

### Security
- **COV subscription table can't be monopolised.** A single source address may now
  hold at most 12 of the 16 COV subscription slots; further new subscriptions from
  that address are refused with `Error(resources)` (existing-subscription refreshes
  are exempt), so one client can no longer fill the table and deny change-of-value to
  everyone else. (A penetration test filled all 16 slots from one source.)
- **Manual-peer address validation.** `POST /api/peers` now rejects a malformed IP
  (dotted-quad with octets 0–255 required) instead of persisting junk like
  `999.1.1.1` to NVS. Outbound peer traffic was already subnet-restricted
  (`ip_allowed`); this closes the input-validation gap at the door.

Deterministic execution and bigger headroom on the S3. The scan now runs objects in a
true dependency order, the ESP32-S3's 8 MB PSRAM is enabled, and a malformed-program
POST can no longer silently wipe the running program.

### Changed
- **Deterministic topological scan order.** `compute_exec` now orders objects by a
  topological sort (Kahn's algorithm) with a stable tiebreak (category, then `order`,
  then id): every object runs after the objects that feed it, so a feed-forward chain
  settles in **one scan** instead of one link-hop per scan. Feedback loops remain legal
  — each cycle's back-edge carries the previous scan's value — and the resolved order is
  reproducible regardless of the order the objects and links were created in.

### Added
- **ESP32-S3 PSRAM (N16R8).** The S3 build enables its 8 MB Octal (OPI) PSRAM
  (`SPIRAM`, OCT mode, 80 MHz), taking free heap from ~180 KB to ~8.1 MB. The real-time
  program is pinned to internal SRAM (with a graceful PSRAM fallback if internal is
  momentarily full while an apply double-buffers) so the scan stays on fast on-chip RAM
  — the measured scan time is unchanged by enabling PSRAM.
- **`GET /api/exec`** — returns the resolved per-scan execution order (object id + name)
  and any feedback back-edges, so the engine's sequencing of a program is visible and
  verifiable.

### Fixed
- **A malformed program POST no longer wipes the program.** A `POST /api/program` body
  with no (or a malformed) `"objects"` array is now rejected with `400` instead of being
  treated as an empty program, so a truncated or corrupt request leaves the running
  program untouched. A valid empty program (`"objects":[]`) still clears it as before.

## [1.7.1] — 2026-12-11

Deterministic execution and bigger headroom on the S3. The scan now runs objects in a
true dependency order, the ESP32-S3's 8 MB PSRAM is enabled, and a malformed-program
POST can no longer silently wipe the running program.

### Changed
- **Deterministic topological scan order.** `compute_exec` now orders objects by a
  topological sort (Kahn's algorithm) with a stable tiebreak (category, then `order`,
  then id): every object runs after the objects that feed it, so a feed-forward chain
  settles in **one scan** instead of one link-hop per scan. Feedback loops remain legal
  — each cycle's back-edge carries the previous scan's value — and the resolved order is
  reproducible regardless of the order the objects and links were created in.

### Added
- **ESP32-S3 PSRAM (N16R8).** The S3 build enables its 8 MB Octal (OPI) PSRAM
  (`SPIRAM`, OCT mode, 80 MHz), taking free heap from ~180 KB to ~8.1 MB. The real-time
  program is pinned to internal SRAM (with a graceful PSRAM fallback if internal is
  momentarily full while an apply double-buffers) so the scan stays on fast on-chip RAM
  — the measured scan time is unchanged by enabling PSRAM.
- **`GET /api/exec`** — returns the resolved per-scan execution order (object id + name)
  and any feedback back-edges, so the engine's sequencing of a program is visible and
  verifiable.

### Fixed
- **A malformed program POST no longer wipes the program.** A `POST /api/program` body
  with no (or a malformed) `"objects"` array is now rejected with `400` instead of being
  treated as an empty program, so a truncated or corrupt request leaves the running
  program untouched. A valid empty program (`"objects":[]`) still clears it as before.

## [1.7.0] — 2026-12-11

Device access control. v1.6.1/1.6.2 closed the cross-site (drive-by) attack without
changing how operators use the device; this release adds the first **on-device
authentication**, so a unit can live on a less-trusted network, plus containment on the
peer-sharing and write paths. The API stays **open until a token is set**, so existing
zero-config deployments keep working unchanged.

### Security
- **Device token (shared bearer / cluster key).** An optional token, set over the serial
  console (`auth set <token>`) or during flashing and stored in NVS. Once set, every
  state-changing endpoint requires `Authorization: Bearer <token>`; reads and the live
  `/ws` stream stay open. Peer units present the same token on device-to-device writes, so
  a fleet flashed with one key interoperates. Constant-time token comparison. New console
  command: `auth | auth set <token> | auth clear`.
- **Token-strength enforcement.** `auth set` refuses a trivially weak token (minimum 8
  characters, at least 4 distinct characters); the batch flasher mirrors the rule
  client-side.
- **SSRF containment.** `RemoteInput`/`RemoteOutput` and the peer endpoints restrict
  outbound target IPs to the unit's own subnet, rejecting loopback, multicast, broadcast,
  and link-local addresses.
- **Write rate-limiting.** A global token bucket (burst 120, ~60 writes/sec) caps the
  state-changing endpoints and returns `429 Too Many Requests` when exceeded. (Persisted
  writes were already debounced — a burst of edits collapses to one NVS commit ~1 s after
  the last.)

### Added
- **Toolbar lock icon reflects the live auth state** (verified by an unauthenticated
  probe): an open padlock when the unit has no token, amber when a token is required but
  the browser doesn't hold a valid one, and a green closed padlock when it does.
- **Batch provisioning in the web flasher.** Set Wi-Fi and one shared cluster token once;
  every board flashed in the session gets them plus a unique `ESP32_<MAC>` hostname,
  scripted over the serial console after flashing. New `host` console command.

### Documentation
- New **`docs/DEVICE_TOKEN_GUIDE.md`** — a plain-language, step-by-step guide to setting
  and using the device token.
- **`docs/SECURITY.md`** updated for v1.7.0 (trust model, a "what v1.7.0 hardened"
  section, and a trimmed roadmap).

## [1.6.2] — 2026-12-11

Security hardening plus a round of performance work — no new features and no change to
how the device is used. Closes the drive-by (cross-site) attack path and tightens
defaults, and cuts the control-scan cost, flash wear, and wiresheet drag overhead. The
device API is still unauthenticated on the LAN (device auth is tracked for a later
release); this release removes the ways a *browser on another origin* could act on the
unit.

### Security
- **CSRF protection on all state-changing endpoints.** Every `POST`
  (`/api/program`, `/api/slot`, `/api/edit`, `/api/dashboard`, `/api/peers`,
  `/api/peersubs`, `/api/peerwrite`) now rejects a request whose `Origin` is a
  different host than the one serving it. The UI's own writes are same-origin and
  device-to-device writes carry no `Origin`, so both still work; a malicious web
  page the operator happens to open can no longer reprogram the unit or drive its
  outputs. The `/ws` upgrade enforces the same check.
- **CORS narrowed.** `Access-Control-Allow-Origin: *` is kept only on the three
  GETs a peer's design-time picker reads cross-origin (`/api/meta`, `/api/program`,
  `/api/slotval`) and removed everywhere else, so other sites can no longer read the
  unit's status, dashboard, or BACnet config cross-origin.
- **Response headers.** `X-Content-Type-Options: nosniff` on every response;
  `X-Frame-Options: DENY` and a `Content-Security-Policy`
  (`object-src/base-uri/frame-ancestors 'none'`) on the page (anti-clickjacking).
- **`/api/status` no longer reads the Wi-Fi passphrase** into memory (it only ever
  exposed the SSID); `wifi_manager_get_credentials()` accepts `NULL` for the pass.
- Stricter dotted-quad IP parsing (rejects trailing junk) on the peer endpoints.

### Performance
- **Scan cost is now O(objects + links), not O(objects × links).** Links are
  resolved once and indexed by destination instead of rescanning every link (and
  locating each source by a linear search) for every object on every cycle, so a
  full 128-object / 300-link program spends a fraction of the per-cycle work it did.
- **Firmware built at `-O2`** (was the IDF default `-Og`) — roughly halves the scan
  time and speeds every hot path, with no extra RAM and no flash-size growth.
- **NVS writes are debounced** — a burst of edits (dragging objects, nudging a
  dashboard slider) now coalesces into a single flash write ~1 s after the last
  change instead of one write per edit, cutting flash wear; the in-memory state
  still updates instantly.
- **Smoother wiresheet dragging on large sheets** — a drag repaints only the moved
  objects and the links touching them, instead of rebuilding the whole SVG scene
  and the mini-map every frame.

See `docs/SECURITY.md` for the trust model and the remaining roadmap.

## [1.6.0] — 2026-12-10

The networked-control release: units now share live data with each other over the
LAN, the wiresheet edits the running engine directly (no Program step), and both
views gain undo/redo. Builds for **ESP32-C6**, **ESP32-WROOM**, and **ESP32-S3**
from one codebase.

### Added
- **Network data sharing** — a unit can **read and write a live slot on another
  ESP_Engine unit** on the same LAN. New objects **`RemoteAnalogInput` /
  `RemoteBinaryInput`** (pull a peer's value into local logic) and
  **`RemoteAnalogOutput` / `RemoteBinaryOutput`** (drive a point on a peer), each
  bound with a **Device → Object → Slot** picker and reporting an `online` status.
  Peers are found by **mDNS auto-discovery** plus a **manual "add by IP"** list
  that persists on the device (NVS) and is shared by both views. Reads ride a
  persistent WebSocket onto the peer's existing live stream; writes go to the
  peer's `POST /api/slot`. New endpoints `GET /api/slotval`, `GET`/`POST /api/peers`,
  `POST /api/peersubs`, `POST /api/peerwrite`.
- **Dashboard widgets can bind to a peer unit** — a gauge/chart/label reads a
  remote point and a slider/toggle/editable/dropdown writes one, with the device
  doing the fetching so the browser makes no cross-origin calls at run time.
- **Undo / redo** — a 2-level history with **independent buffers for the wiresheet
  and the dashboard**. **Ctrl+Z** / **Ctrl+Y** (or **Ctrl+Shift+Z**) and two
  toolbar buttons; reverses recent structural edits and deletes.
- **Right-click context menu** on the canvas — Cut / Copy / Paste / Duplicate plus
  the Objects and My Library submenus, acting on the whole selection.

### Changed
- **The wiresheet now edits the running engine directly — the Program button is
  gone.** Adding, deleting, wiring, moving or renaming an object and changing the
  scan rate each apply immediately (`POST /api/edit`), the same way a property-panel
  value edit already did (`POST /api/slot`). The sheet is always live; undo/redo
  takes the place of "revert by not Programming."
- **Objects renamed** — `RemoteInput`/`RemoteOutput` → `RemoteAnalogInput`/
  `RemoteAnalogOutput`, and the `Multivibrator` output slot `q` → `out`. Old
  backups still load (back-compat aliases).
- **`POST /api/slot`** now also accepts a slot **index** (`idx`) as an alternative
  to the slot name.

### Fixed
- **Other objects' live values flickered to zero while dragging one** — a redraw
  during a drag rebuilt nodes from their stored (program-load) values instead of
  the latest live ones. The live stream now updates the local model too, so values
  (e.g. a priority output at 16) hold steady through a move. Device values were
  never affected.
- **A priority output could drop to zero when its object was moved** — moves use
  the incremental edit path and no longer re-apply the whole program.
- **Objects could be dragged off-canvas** out of reach — nodes are now clamped to
  the top-left origin.
- **Pasting or copying an input/output object errored on a duplicate pin / BACnet
  instance** — a pin now defaults to **−1** (object disabled) on paste/copy and is
  accepted as a valid "unset," so the edit goes through and you set the pin after.

## [1.5.0] — 2026-12-04

The operator-dashboard release: a second browser view for running the system,
reusable logic blocks, and a round of performance and robustness work. Builds for
**ESP32-C6**, **ESP32-WROOM**, and **ESP32-S3** from one codebase.

### Added
- **Operator Dashboard** — a second view (toggle **Wiresheet | Dashboard**) with
  configurable widgets (gauge, slider, chart, toggle, editable value, dropdown,
  text label), each bound to an object slot and driven live over the same
  WebSocket. The layout is stored **on the device** (shared by every client) and
  is **responsive** (stacks full-width on phones). New `GET`/`POST /api/dashboard`;
  **Backup** now includes the dashboard alongside the wiresheet.
- **User Library** — save a selected group of objects *with their links* as a
  named, reusable block in the browser (`Ctrl+G` / ＋ Save), drag it onto any
  controller's sheet (all-or-nothing, with cross-chip and firmware-version
  checks), and **export/import** the library as JSON to share.
- **Per-priority enable gates** (`en1`/`en5`/`en16`) on every commandable object
  (`BinaryOutput`, `AnalogOutput`, `BACnetAV`, `BACnetBV`) — wire a boolean to
  release a priority level at runtime (something a value link alone can't do).
- **`AnalogOutput` on every chip** — a commandable BACnet AO on the C6/S3 (inert
  pin) and a DAC output on the WROOM, so logic restores cleanly across boards.
- Wiresheet UX — a **capacity readout** (`obj N/128 · links N/300`) with limit
  guards, an **icon toolbar**, a **collapsible/resizable** library panel, and a
  floating **mini-map**.

### Changed
- **Validation errors now name the offending object and slot**, e.g.
  `pin is not a valid digital GPIO on this chip on "BinaryOutput" (id 5, slot pin=23)`
  — far easier to fix a rejected Program, especially after restoring a backup from
  another board.
- **BACnet hardening** — device-management password support and bounds-checking on
  ReadPropertyMultiple buffers.

### Performance
- **Dual-core scan/network split** on the S3 and WROOM — the real-time scan is
  pinned to its own CPU core while Wi-Fi / web / BACnet run on the other, so a
  network burst can't stretch the scan period. No-op on the single-core C6.
- **Reduced hot-path lock holds** — the live-value stream snapshots slots under
  the lock and formats JSON outside it, so the scan and web stack run in parallel
  instead of taking turns.
- **S3 32 KB instruction cache** (from the default 16 KB) — keeps the scan's code
  resident despite cross-core cache sharing, bringing the S3's scan time in line
  with the C6's.

### Fixed
- **Live values froze on a second browser** — the `/ws` client table leaked
  abandoned sockets; it now reclaims slots on close, evicts the oldest when full,
  and multiple browsers stream concurrently.
- **Blank dashboard on load** — raised the HTTP socket headroom and load the
  dashboard assets on demand, so the startup request burst no longer drops one.
- **Dashboard writes now sync back to the wiresheet model**, so a later Program
  doesn't clobber a value changed from the dashboard.

## [1.0.0]

Initial release — the Niagara-style control engine: browser wiresheet editor,
~43 function-block object types (Niagara kitControl set), up to 128 objects /
300 links on a fixed scan, NVS persistence with auto-run on boot, a BACnet/IP
server (AI/AV/BI/BO/BV + AO, commandable with a 16-level priority array), mDNS,
a serial console, and a self-contained Web-Serial flasher. Targets: ESP32-C6,
ESP32-WROOM, ESP32-S3.
