# ESP_Engine

A small **Niagara-style control engine** for the **ESP32** (C6, WROOM, and S3),
configured from a browser **wiresheet**. You drag function-block objects onto a
sheet, and wire their slots together — each change applies to the running engine
immediately, and the device keeps running that logic on a fixed scan straight from
flash, with no PC or browser needed after. Points are also exposed over
**BACnet/IP** for a building controller to read, command, and **subscribe to for
change-of-value (COV)** updates, and a unit can share live values with **other
ESP_Engine units** on the same network.

Wi-Fi credentials are entered over the serial console and stored in NVS, so the
device joins your network on boot and serves the wiresheet at its IP.

## Documentation

- **[User Guide](docs/USER_GUIDE.md)** — install, Wi-Fi setup, the wiresheet
  editor, BACnet, console & API reference, per-board notes, troubleshooting.
- **[Object Guide](docs/OBJECT_GUIDE.md)** — every function block and its slots.
- **[Formula Guide](docs/FORMULA_GUIDE.md)** — the Formula block's expression language:
  operators, functions, the `X`/`Y`/`Z`/`W` inputs and tunable params `a`–`d`, with
  worked HVAC / chiller / BMS examples.
- **[Control Engine](docs/CONTROL_ENGINE.md)** — engine internals: the dataflow model,
  the scan loop, and how deterministic one-scan execution is achieved.
- **[BACnet PICS](docs/PICS.md)** — protocol conformance statement.
- **[BACnet Priority Guide](docs/PRIORITY_GUIDE.md)** — how commandable outputs/values
  arbitrate the 16-level priority array, with examples and diagrams.
- **[Security](docs/SECURITY.md)** — trust model, hardening, and deployment guidance.
- **[Device Token Guide](docs/DEVICE_TOKEN_GUIDE.md)** — plain-language, step-by-step
  setup for locking a unit with a shared token.
- **[Changelog](CHANGELOG.md)** — version history.

## How it works

- **Objects** have named **slots** (`config`, `in`, `out`). **Links** copy one
  object's `out` into another's `in`.
- A FreeRTOS **scan task** runs every object once per cycle (default **50 ms**,
  adjustable) in a **deterministic topological order** — each object runs after the
  objects that feed it, so a feed-forward chain settles in **one scan** (not one
  link-hop per scan). Feedback loops are still allowed: the back-edge simply carries
  the previous scan's value. `GET /api/exec` reports the resolved order and any
  back-edges.
- The whole program (objects + links + values + names + positions) is saved to
  **NVS** and **auto-runs on boot**.

## Object library

See the **[Object Guide](docs/OBJECT_GUIDE.md)** for every slot and default.

| Group | Objects |
| --- | --- |
| **Inputs** | `BinaryInput` (GPIO → bool, pull/invert), `AnalogInput` (ADC → float, raw 0–4095) |
| **Control** | Niagara-style kitControl set — **Math** (`Add`/`Subtract`/`Multiply`/`Divide`/`Minimum`/`Maximum`/`Average`/`AbsValue`/`Negative`), **Logic & compare** (`And`/`Or`/`Xor`/`Not`, `Equal`/`NotEqual`/`GreaterThan`/`GreaterThanEqual`/`LessThan`/`LessThanEqual`), **Timers & latches** (`OnDelay`/`OffDelay`/`OneShot`/`SRLatch`/`Counter`), **Selectors** (`NumericSwitch`/`BooleanSwitch`/`Select`/`Hysteresis`), **HVAC** (`Reset`/`Tstat`/`SequenceLinear`), plus `PID`, `Multivibrator`, `Ramp`, `RateLimiter`, and **`Formula`** (type a math expression `out = f(X,Y,Z,W)` with tunable params `a`–`d`) |
| **Outputs** | `BinaryOutput` (bool → GPIO), `RgbLed` (R/G/B → WS2812 via RMT), `AnalogOutput` (commandable AO on every chip; also drives a **DAC** pin on the WROOM) — outputs are **commandable** (16-level BACnet priority array) |
| **BACnet** | `BACnetServer` (configure/enable the server), `BACnetAV` / `BACnetBV` (**commandable** analog/binary values with a 16-level priority array) |
| **Remote** | `RemoteAnalogInput` / `RemoteBinaryInput` (read a live slot on another ESP_Engine unit), `RemoteAnalogOutput` / `RemoteBinaryOutput` (write one) — bound by Device → Object → Slot, with an `online` flag |

All analog values are 32-bit float. The object library and pin dropdowns are
**data-driven** from `/api/meta`, so they match whichever target you flashed:

| Target | Onboard RGB LED | DAC pin (`AnalogOutput`) | ADC input GPIOs |
| --- | --- | --- | --- |
| **ESP32-C6** | WS2812 on GPIO8 | — (AO engine/BACnet only) | 0–6 |
| **ESP32-WROOM** | none | GPIO25 / GPIO26 | 32–39 |
| **ESP32-S3** | WS2812 on GPIO48 | — (AO engine/BACnet only) | 1–10 |

## Wiresheet UI (served at `http://<device-ip>/`)

- **Library side panel** — drag an object onto the canvas, or **right-click** the
  canvas to add one at the cursor.
- **Wire** a right (output) port to a left (input) port; links are type-checked
  (bool↔bool, float↔float).
- **Property panel** — edit a selected object's name and unlinked slot values;
  pins are dropdowns of valid GPIOs. Editing a value here is a **live edit** —
  applied to the running engine immediately (no re-program needed).
- **Rubber-band** select; **right-click** for Cut / Copy / Paste / Duplicate (plus
  the Objects / My Library menus); **Ctrl+X / Ctrl+C / Ctrl+V** and **Del** to
  remove. Object names are unique and positions are preserved.
- **Edits are live** — adding, deleting, wiring, moving or renaming an object and
  changing the scan rate apply to the running engine **immediately** (there is no
  Program step). **Undo / Redo** (Ctrl+Z / Ctrl+Y, 2-level) reverses recent
  changes; **Clear** blanks the sheet and the device.
- **Backup / Restore** — download the sheet as JSON, or load one back (checked
  against this chip's types and pins before it loads).
- **Live monitor** — slot values stream over a WebSocket (~4 Hz) and overlay on
  the ports; a scan-time readout shows the real cycle time. Auto-reconnects.
- **User Library** — save a selected group of objects (with their links) as a
  named, reusable block in the browser, then drag it onto any controller's sheet;
  export/import as JSON to share. A floating **mini-map** aids navigation.

### Dashboard (operator view)

A second view — toggle **Wiresheet | Dashboard** at the top left — gives operators
a configurable screen to watch and control points without seeing the logic.
**Widgets** (gauge, slider, chart, toggle, editable value, dropdown, text label)
are each **bound to an object slot**, driven live over the same WebSocket, and the
layout is **stored on the device** (so every client sees the same screen) and is
**responsive** (stacks full-width on phones). See the
**[User Guide](docs/USER_GUIDE.md)** for building one.

### Network data sharing (peer units)

A unit can read and write a live slot on **another ESP_Engine unit** on the same
network. In the wiresheet, **`RemoteAnalogInput` / `RemoteBinaryInput`** pull a
peer's value into local logic and **`RemoteAnalogOutput` / `RemoteBinaryOutput`**
drive a point on a peer; each is bound with a **Device → Object → Slot** picker and
reports an `online` flag. Dashboard widgets can bind to a peer the same way. Peers
are found by **mDNS** and can also be **added manually by IP** (saved on the device
and shared by both views). The device does the fetching — reads ride a persistent
WebSocket to the peer's live stream, writes go to the peer's `POST /api/slot` — so
the browser makes no cross-origin calls at run time.

### HTTP API

| Endpoint | Purpose |
| --- | --- |
| `GET /api/meta` | object-type catalog + valid pin lists + `chip` (drives the UI) |
| `GET /api/program` | current program as JSON |
| `GET /api/exec` | resolved per-scan execution order + any feedback back-edges |
| `POST /api/program` | validate, persist, hot-swap the whole program |
| `POST /api/edit` | apply one incremental edit (add/del object or link, move, rename, scan) |
| `POST /api/slot` | live-edit one slot `{id, slot\|idx, value}` (no reprogram) |
| `GET /api/dashboard` | stored dashboard layout as JSON |
| `POST /api/dashboard` | persist the dashboard layout to NVS |
| `GET /api/slotval` | read one live slot `?id=&idx=\|slot=` (used for peer reads) |
| `GET /api/peers` | discovered (mDNS) + saved manual peer units |
| `POST /api/program?keep=1&rev=N` | change the running program without a restart (409 if it changed since `rev`) |
| `POST /api/peers` | add/remove a saved manual peer `{op, ip, name?}` |
| `POST /api/peersubs` | register the dashboard's peer subscriptions (device fetches them) |
| `POST /api/peerwrite` | relay a dashboard write to a peer's slot |
| `GET /api/bacnet` | BACnet/IP server status |
| `GET /ws` | WebSocket stream of live slot values |

## Build & flash

ESP-IDF v5.4.x. Builds for `esp32c6`, `esp32` (WROOM), or `esp32s3`:

```powershell
. C:\esp\v5.4.4\esp-idf\export.ps1
idf.py set-target esp32c6        # or: esp32 | esp32s3
idf.py build
idf.py -p COM7 flash monitor     # your board's COM port
```

Or flash a prebuilt image from the browser with the self-contained Web-Serial
flasher (`tools/flasher/`), which reads the chip and writes the matching build.

## Serial console commands

Prompt `engine>` on UART0 (115200 baud):

| Command | Description |
| --- | --- |
| `wifi_set <ssid> [password]` | store Wi-Fi credentials in NVS |
| `wifi_connect` / `wifi_disconnect` / `wifi_status` / `wifi_erase` | manage Wi-Fi |
| `wifi_scan` | scan nearby APs (SSID / ch / RSSI / auth / PHY) |
| `prog_show` / `prog_clear` | dump / clear the current program |
| `prog_load "<json>"` | load a program from JSON (serial form of `POST /api/program`) |
| `prog_demo` / `prog_live` | load the LED self-test demo / print live slot values |
| `obj_count` | number of loaded objects |
| `scan_period [ms]` | get/set the scan period |
| `bacnet_status` | BACnet/IP server status |
| `help` | list all commands |

## Source layout

| File | Responsibility |
| --- | --- |
| `main/engine.c/.h` | program model, scan task, NVS persistence, JSON, validation |
| `main/objects.c/.h` | object-type table, eval functions, GPIO/ADC/RMT binding |
| `main/expr.c/.h` | Formula expression compiler (→ RPN) + evaluator |
| `main/web_api.c/.h` | `/api/*` + `/ws` handlers |
| `main/web_server.c/.h` | HTTP server + embedded asset serving |
| `main/bacnet_bridge.c/.h` | BACnet/IP server + engine publish/read bridge |
| `main/net_remote.c/.h` | peer discovery + remote-slot read/write (`RemoteAnalog*`/`RemoteBinary*`) |
| `main/wifi_manager.c/.h` | Wi-Fi STA + credential storage |
| `main/console_cmds.c/.h` | serial REPL commands |
| `main/index.html`, `app.js`, `dashboard.js`, `style.css` | the wiresheet + dashboard UI (embedded in flash) |

## Notes

- Partitions: a custom table (`partitions.csv`) with an **enlarged ~152 KB NVS**,
  so a full program (up to 128 objects / 300 links) persists with headroom.
  Credentials and the program are stored in NVS (plaintext; enable NVS encryption
  if required). A full erase or partition change wipes NVS — **Backup** first.
- On **dual-core boards (S3, WROOM)** the scan is pinned to its own CPU core while
  Wi-Fi, the web server and BACnet run on the other, so network bursts don't
  disturb scan timing; the single-core **C6** runs everything on one core
  (behaviour unchanged).
- Voltage-scaled analog input and HSV colour are left for later.
