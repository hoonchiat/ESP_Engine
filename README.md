# ESP_Engine

A small **Niagara-style control engine** for the ESP32-C6, configured from a
browser **wiresheet**. You drag function-block objects onto a sheet, wire their
slots together, press **Program**, and the device runs that logic on a fixed
scan — standalone, straight from flash, with no PC or browser needed after.

Wi-Fi credentials are entered over the serial console and stored in NVS, so the
device joins your network on boot and serves the wiresheet at its IP.

## Documentation

- **[User Guide](docs/USER_GUIDE.md)** — install, Wi-Fi setup, the wiresheet
  editor, BACnet, console & API reference, per-board notes, troubleshooting.
- **[Object Guide](docs/OBJECT_GUIDE.md)** — every function block and its slots.
- **[BACnet PICS](docs/PICS.md)** — protocol conformance statement.

## How it works

- **Objects** have named **slots** (`config`, `in`, `out`). **Links** copy one
  object's `out` into another's `in`.
- A FreeRTOS **scan task** runs every object once per cycle (default **50 ms**,
  adjustable) in the order **inputs → control → outputs**. A value propagates one
  link-hop per scan; feedback loops are allowed.
- The whole program (objects + links + values + names + positions) is saved to
  **NVS** and **auto-runs on boot**.

## Object library

| Category | Objects |
| --- | --- |
| **Inputs** | `BinaryInput` (GPIO → bool), `AnalogInput` (ADC GPIO0–6 → float, raw 0–4095) |
| **Control** | `Add2`, `Sub2`; `CEq`/`CLg`/`CLe`/`CLgE`/`CLeE` (compare → bool); `And2`/`Or2`/`Xor2`/`Not`; `PID`; `Multivibrator` (square-wave); `Ramp` (sawtooth/triangle); `RateLimiter` (slew) |
| **Outputs** | `BinaryOutput` (bool → GPIO), `RgbLed` (R/G/B → onboard WS2812 on GPIO8, via RMT) |

All analog values are 32-bit float. (There is no `AnalogOutput`: the C6 has no DAC.)

## Wiresheet UI (served at `http://<device-ip>/`)

- **Library side panel** — drag an object onto the canvas, or **right-click** the
  canvas to add one at the cursor.
- **Wire** a right (output) port to a left (input) port; links are type-checked
  (bool↔bool, float↔float).
- **Property panel** — edit a selected object's name and unlinked slot values;
  pins are dropdowns of valid GPIOs.
- **Rubber-band** select, **Ctrl+C / Ctrl+V** to duplicate, **Del** to remove.
  Object names are unique and positions are preserved.
- **Program** pushes the sheet to the engine; **Clear** blanks the canvas (the
  device keeps running until you Program an empty sheet).
- **Live monitor** — slot values stream over a WebSocket and overlay on the ports.

### HTTP API

| Endpoint | Purpose |
| --- | --- |
| `GET /api/meta` | object-type catalog + valid pin lists (drives the UI) |
| `GET /api/program` | current program as JSON |
| `POST /api/program` | validate, persist, hot-swap the program |
| `GET /ws` | WebSocket stream of live slot values |

## Build & flash

ESP-IDF v5.4.x, target `esp32c6`:

```powershell
. C:\esp\v5.4.4\esp-idf\export.ps1
idf.py set-target esp32c6
idf.py build
idf.py -p COM7 flash monitor
```

## Serial console commands

Prompt `engine>` on UART0 (the CH340K bridge):

| Command | Description |
| --- | --- |
| `wifi_set <ssid> [password]` | store Wi-Fi credentials in NVS |
| `wifi_connect` / `wifi_status` / `wifi_erase` | manage Wi-Fi |
| `prog_show` | dump the current program as JSON |
| `prog_clear` | clear the program |
| `obj_count` | number of loaded objects |
| `scan_period [ms]` | get/set the scan period |
| `help` | list all commands |

## Source layout

| File | Responsibility |
| --- | --- |
| `main/engine.c/.h` | program model, scan task, NVS persistence, JSON, validation |
| `main/objects.c/.h` | object-type table, eval functions, GPIO/ADC/RMT binding |
| `main/web_api.c/.h` | `/api/*` + `/ws` handlers |
| `main/web_server.c/.h` | HTTP server + embedded asset serving |
| `main/wifi_manager.c/.h` | Wi-Fi STA + credential storage |
| `main/console_cmds.c/.h` | serial REPL commands |
| `main/index.html`, `app.js`, `style.css` | the wiresheet UI (embedded in flash) |

## Notes

- Flash config: 4 MB, "single app, large" partition. Credentials and the program
  are stored in NVS (plaintext; enable NVS encryption if required).
- Pull-up/down config, voltage-scaled analog input, HSV color, and larger
  programs via a filesystem are left for later.
