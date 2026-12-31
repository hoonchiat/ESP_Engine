# ESP_Engine

A small **Niagara-style control engine** for the **ESP32-S3**,
configured from a browser **wiresheet**. You drag function-block objects onto a
sheet, and wire their slots together — each change applies to the running engine
immediately, and the device keeps running that logic on a fixed scan straight from
flash, with no PC or browser needed after. Points are also exposed over
**BACnet/IP** for a building controller to read, command, and **subscribe to for
change-of-value (COV)** updates, and a unit can share live values with **other
ESP_Engine units** on the same network.

New in 2.4: the AI [uses fewer tokens](docs/v2/AI_GUIDE.md#use-fewer-tokens) and shows how many. Since 2.3 it works with
**[OpenRouter](docs/v2/AI_GUIDE.md#openrouter)**, one key for models of many makers, since 2.2 with
**[DeepSeek](docs/v2/AI_GUIDE.md#deepseek)**, and in the Windows program with **[OpenCode](docs/v2/AI_GUIDE.md#opencode-windows-version-only)**.

**[Scripts](docs/v2/SCRIPT_GUIDE.md)**, since 2.1: write your own object in a small C-like language,
with its own inputs, outputs and saved settings, in an editor beside the wiresheet, or let the [AI in that editor](docs/v2/SCRIPT_GUIDE.md#10-let-the-ai-write-it) write it.

Describe an HVAC application or a change in plain words, and the
**[AI builds it on the wiresheet](agent/README.md)**, in metric or imperial units. You read the changes and the tests,
then put it live without restarting the engine.

The same engine and web page also run on a Windows PC, with no hardware.

**[Download 2.5.0](https://github.com/hoonchiat/ESP_Engine/releases/tag/v2.5.0)**: a web flasher for the ESP32-S3, and the Windows
program. What changed is in the [changelog](CHANGELOG.md).

Wi-Fi credentials are entered over the serial console and stored in NVS, so the
device joins your network on boot and serves the wiresheet at its IP.

## Documentation

- **[User Guide](docs/v2/USER_GUIDE.md)** — install, Wi-Fi setup, the wiresheet
  editor, BACnet, console & API reference, board notes, troubleshooting.
- **[AI User Guide](docs/v2/AI_GUIDE.md)** — set up an AI service, build your first
  application, and examples to copy.
- **[Object Guide](docs/v2/OBJECT_GUIDE.md)** — every function block and its slots.
- **[Formula Guide](docs/v2/FORMULA_GUIDE.md)** — the Formula block's expression language:
  operators, functions, the `X`/`Y`/`Z`/`W` inputs and tunable params `a`–`d`, with
  worked HVAC / chiller / BMS examples.
- **[Script Guide](docs/v2/SCRIPT_GUIDE.md)** — write your own object, step by step.
  With 25 **[examples to copy](docs/v2/SCRIPT_EXAMPLES.md)** and the **[language reference](docs/v2/SCRIPT_LANGUAGE.md)** with all **[functions](docs/v2/SCRIPT_FUNCTIONS.md)**.
- **[Control Engine](docs/v2/CONTROL_ENGINE.md)** — engine internals: the dataflow model,
  the scan loop, and how deterministic one-scan execution is achieved.
- **[BACnet PICS](docs/v2/PICS.md)** — protocol conformance statement.
- **[Supervisor Guide](docs/v2/SUPERVISOR_GUIDE.md)** — schedules from the BMS, a lost BMS, after-hours button.
- **[Ventilation Guide](docs/v2/VENTILATION_GUIDE.md)** — minimum outdoor air: airflow, damper position, CO2.
- **[VAV Guide](docs/v2/VAV_GUIDE.md)** — VAV boxes and their air handler: requests, trim and respond.
- **[Fault Guide](docs/v2/FAULT_GUIDE.md)** — fault detection for air handlers, and the ASHRAE check button.
- **[BACnet Priority Guide](docs/v2/PRIORITY_GUIDE.md)** — how commandable outputs/values
  arbitrate the 16-level priority array, with examples and diagrams.
- **[Security](docs/v2/SECURITY.md)** — trust model, hardening, and deployment guidance.
- **[Device Token Guide](docs/v2/DEVICE_TOKEN_GUIDE.md)** — plain-language, step-by-step
  setup for locking a unit with a shared token.
- **[ASHRAE plan](docs/v2/ASHRAE_PLAN.md)** — what the AI's applications follow today, and what is planned.
- **[Changelog](CHANGELOG.md)** — version history.
- **[AI_wiresheet](agent/README.md)** — describe an application and the AI builds it.
- **[Windows program](port/win/README.md)** — run it on a PC, or build it.
- **[1.x documentation](docs/v1/README.md)** — for units on 1.8.3 and earlier.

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

See the **[Object Guide](docs/v2/OBJECT_GUIDE.md)** for every slot and default.

| Group | Objects |
| --- | --- |
| **Inputs** | `BinaryInput` (GPIO → bool, pull/invert), `AnalogInput` (ADC → float, raw 0–4095), and the board points `UniversalInput` / `UniversalContact` (UI1–UI16) |
| **Control** | Niagara-style kitControl set — **Math** (`Add`/`Subtract`/`Multiply`/`Divide`/`Minimum`/`Maximum`/`Average`/`AbsValue`/`Negative`), **Logic & compare** (`And`/`Or`/`Xor`/`Not`, `Equal`/`NotEqual`/`GreaterThan`/`GreaterThanEqual`/`LessThan`/`LessThanEqual`), **Timers & latches** (`OnDelay`/`OffDelay`/`OneShot`/`SRLatch`/`Counter`), **Selectors** (`NumericSwitch`/`BooleanSwitch`/`Select`/`Hysteresis`), **HVAC** (`Reset`/`Tstat`/`SequenceLinear`/`CurveFit`/`Psychrometric`), plus `PID`, `Multivibrator`, `Ramp`, `RateLimiter`, and **`Formula`** (type a math expression `out = f(X,Y,Z,W)` with tunable params `a`–`d`) |
| **Scripts** | Objects that you write yourself, with your own slots |
| **Outputs** | `BinaryOutput` (bool → GPIO), `RgbLed` (R/G/B → WS2812 via RMT), `AnalogOutput` (commandable BACnet AO), and the board points `BoardAnalogOutput` (AO1–AO8) / `BoardBinaryOutput` (DO1–DO8) — outputs are **commandable** (16-level BACnet priority array) |
| **BACnet** | `BACnetServer` (configure/enable the server), `BACnetAV` / `BACnetBV` (**commandable** analog/binary values with a 16-level priority array), `Supervisor` (the schedule of the BMS, with an alarm when the BMS is lost; under **Inputs**) |
| **Remote** | `RemoteAnalogInput` / `RemoteBinaryInput` (read a live slot on another ESP_Engine unit), `RemoteAnalogOutput` / `RemoteBinaryOutput` (write one) — bound by Device → Object → Slot, with an `online` flag |

The **board points** are for a 16 UI / 8 AO / 8 DO board that is not designed yet: until it
exists you type the input readings on the wiresheet, and the outputs drive no terminal.

All analog values are 32-bit float. The object library and pin dropdowns are
**data-driven** from `/api/meta`:

| Target | Module | Onboard RGB LED | ADC input GPIOs |
| --- | --- | --- | --- |
| **ESP32-S3** | WROOM-1 **N16R8** (16 MB flash, 8 MB octal PSRAM) | WS2812 on GPIO48 | 1, 2, 4–10 |

**ESP32-C6 and ESP32-WROOM:** the last release for these is [v1.8.3](https://github.com/hoonchiat/ESP_Engine/releases/tag/v1.8.3). Version
2.0.0 and later run on the ESP32-S3 only. Use the [1.x documentation](docs/v1/README.md) with it.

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
- **Scripts** — **+ New script** opens an editor beside the sheet, with live values and a test in the browser.
- **Backup / Restore** — download the sheet, all scripts and the dashboard as JSON, or load one back
  (checked against this chip's types and pins before it loads).
- **My Library** — save a selected group of objects, with their links and scripts, in the browser and drag it
  onto a sheet again. Export and Import [share it](docs/v2/SCRIPT_GUIDE.md#share-a-script) as a file.
- **Live monitor** — slot values stream over a WebSocket (~4 Hz) and overlay on
  the ports; a scan-time readout shows the real cycle time. Auto-reconnects.
- **Light or dark style** and **text size** (85% to 150%), remembered by each browser.
- **Links go around objects** instead of crossing them.
- A floating **mini-map** helps on a large sheet.

### Dashboard (operator view)

A second view — toggle **Wiresheet | Dashboard** at the top left — gives operators
a configurable screen to watch and control points without seeing the logic.
**Widgets** (gauge, slider, chart, toggle, editable value, dropdown, text label)
are each **bound to an object slot**, driven live over the same WebSocket, and the
layout is **stored on the device** (so every client sees the same screen) and is
**responsive** (stacks full-width on phones). See the
**[User Guide](docs/v2/USER_GUIDE.md)** for building one.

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
| `POST /api/expr` | change a Formula object's expression `{id, expr}` |
| `GET /api/scripts` | every script with its slots |
| `GET /api/script?id=N` | live variables, print log and fault of a script object |
| `POST /api/script` | add, change, rename or delete a script |
| `POST /api/board` | type in what a board input reads, until the board exists |
| `POST /api/relay` | Windows only: sends an AI request to OpenCode, for a browser on the same PC |
| `GET /api/bacnet` | BACnet/IP server status |
| `GET /ws` | WebSocket stream of live slot values |

## Build & flash

ESP-IDF v5.4.x, for the ESP32-S3:

```powershell
. C:\esp\v5.4.4\esp-idf\export.ps1
idf.py set-target esp32s3
idf.py build
idf.py -p COM7 flash monitor     # your board's COM port
```

Or flash a prebuilt image from the browser: download **`ESP_Engine-flasher.html`** from the
[release](https://github.com/hoonchiat/ESP_Engine/releases/tag/v2.5.0) and open it in desktop Chrome or
Edge. It works offline, and can update a board that runs 2.x without losing its program. [How it is made](tools/flasher/README.md).

For the Windows program, see [port/win](port/win/README.md).

## Serial console commands

Prompt `engine>` on UART0 (115200 baud):

| Command | Description |
| --- | --- |
| `wifi_set <ssid> [password]` | store Wi-Fi credentials in NVS |
| `wifi_connect` / `wifi_disconnect` / `wifi_status` / `wifi_erase` | manage Wi-Fi |
| `wifi_scan` | scan nearby APs (SSID / ch / RSSI / auth / PHY) |
| `config` | set Wi-Fi, hostname and the BACnet password step by step |
| `host [name]` | show or set the hostname |
| `auth` / `auth set <token>` / `auth clear` | show, set or remove the [device token](docs/v2/DEVICE_TOKEN_GUIDE.md) |
| `prog_show` / `prog_clear` | dump / clear the current program |
| `prog_load "<json>"` | load a program from JSON (serial form of `POST /api/program`) |
| `prog_demo` / `prog_live` | load the LED self-test demo / print live slot values |
| `obj_count` | number of loaded objects |
| `scan_period [ms]` | get/set the scan period |
| `bacnet_status` | BACnet/IP server status |
| `heap` | free memory |
| `help` | list all commands |

## Source layout

| File | Responsibility |
| --- | --- |
| `main/engine.c/.h` | program model, scan task, NVS persistence, JSON, validation |
| `main/objects.c/.h` | object-type table, eval functions, GPIO/ADC/RMT binding |
| `main/expr.c/.h` | Formula expression compiler (→ RPN) + evaluator |
| `main/script.c/.h` | script compiler and the machine that runs its bytecode |
| `main/web_api.c/.h` | `/api/*` + `/ws` handlers |
| `main/web_server.c/.h` | HTTP server + embedded asset serving |
| `main/bacnet_bridge.c/.h` | BACnet/IP server + engine publish/read bridge |
| `main/net_remote.c/.h` | peer discovery + remote-slot read/write (`RemoteAnalog*`/`RemoteBinary*`) |
| `main/wifi_manager.c/.h` | Wi-Fi STA + credential storage |
| `main/console_cmds.c/.h` | serial REPL commands |
| `main/board_io.h`, `board_io_bench.c` | the board points, and the stand-in for the board |
| `main/index.html`, `app.js`, `route.js`, `dashboard.js`, `style.css`, `favicon.ico` | the wiresheet + dashboard UI (embedded in flash) |
| `main/ide.js` | the script editor, built from `agent/` |
| `main/ai.js`, `ai_sim.wasm` | both AIs, and the simulator for their tests and the script test, built from `agent/` |
| `main/auth_store.c/.h`, `dash_store.c/.h` | the device token, the stored dashboard |
| `tests/` | tests of the script language, fuzzing and Semgrep |
| `port/win/` | the Windows program |

## Notes

- Partitions: a custom table (`partitions.csv`) with an **enlarged ~152 KB NVS**,
  so a full program (up to 128 objects / 300 links) persists with headroom.
  Credentials and the program are stored in NVS (plaintext; enable NVS encryption
  if required). A full erase or partition change wipes NVS — **Backup** first.
- The scan is pinned to its own CPU core while Wi-Fi, the web server and BACnet run
  on the other, so network bursts don't disturb scan timing.
- Voltage-scaled analog input and HSV colour are left for later.
