# ESP_Engine — User Guide

ESP_Engine is a small **Niagara-style control engine** for the ESP32, programmed
from a browser **wiresheet**. You drag function-block *objects* onto a sheet,
wire their slots together, press **Program**, and the device runs that logic on a
fixed scan — standalone, straight from flash, with no PC or browser attached
afterward. It also exposes its points over **BACnet/IP** so a building-management
system can read and command them, and a built-in **dashboard** gives operators a
configurable screen to watch and control those points from any phone, tablet or PC.

This guide covers installing, setting up, and operating the device. For the
details of every function block, see the companion **[Object Guide](OBJECT_GUIDE.md)**.
For the BACnet conformance statement, see **[PICS.md](PICS.md)**.

---

## 1. Supported boards

ESP_Engine builds for three targets from one codebase. The UI is **data-driven**
(it reads the chip's real capabilities from `/api/meta`), so the object library
and pin dropdowns automatically match whichever board you flashed.

| Target | `idf.py` target | Onboard RGB LED | Analog output (DAC) | ADC input GPIOs |
| --- | --- | --- | --- | --- |
| **ESP32-C6** | `esp32c6` | WS2812 on **GPIO8** | — (no DAC; AO engine/BACnet only) | 0–6 |
| **ESP32-WROOM** (classic ESP32) | `esp32` | none onboard | **GPIO25 / GPIO26** | 32–39 |
| **ESP32-S3** | `esp32s3` | WS2812 on **GPIO48** (see note) | — (no DAC; AO engine/BACnet only) | 1–10 |

- The **WROOM** is the only target with a real **DAC**. The **`AnalogOutput`**
  object is available on **every** target so logic restores across chips — on the
  WROOM it drives the DAC pin, on the C6/S3 it is a commandable **BACnet AO** with
  an inert `pin`.
- On many **YD-ESP32-S3** boards the onboard WS2812 data line is wired through an
  **open solder jumper labelled "RGB"** — you must bridge that pad for the LED to
  light. See [§11 Board-specific notes](#11-board-specific-notes).

---

## 2. Install the firmware

### Option A — Web flasher (no toolchain)

The repo ships a **self-contained Web-Serial flasher** that embeds all three
builds and flashes the one matching your chip.

1. Open `tools/flasher/ESP_Engine-flasher.html` in **desktop Chrome or Edge**
   (Web Serial isn't available in Firefox, Safari, or on mobile).
   > The committed repo contains the *template* and `build.ps1`; the ~4 MB
   > generated `ESP_Engine-flasher.html` is produced locally — see
   > `tools/flasher/build.ps1` for how to stage the firmware and regenerate it.
2. **Choose firmware** — C6, WROOM, or S3.
3. **Connect & verify chip** — plug the board in over USB, click connect, pick the
   serial port. The flasher reads the chip and warns if it doesn't match your
   choice.
4. **Erase & flash** — wipes the chip and writes the firmware. Don't unplug until
   it says *done*.

> **Erase & flash wipes everything**, including any saved Wi-Fi credentials and
> control program. You'll redo first-boot setup afterward.

### Option B — Build from source (ESP-IDF v5.4.x)

```powershell
. C:\esp\v5.4.4\esp-idf\export.ps1
idf.py set-target esp32c6        # or: esp32  |  esp32s3
idf.py build
idf.py -p COM7 flash monitor     # use your board's COM port
```

- `idf.py set-target` triggers a full clean rebuild (~4 min); re-running it for
  the *same* target is a no-op.
- To update firmware **without erasing** the saved program and Wi-Fi creds, use
  `idf.py -p COMx app-flash` (an ordinary `flash` that doesn't change the
  partition table also keeps NVS).

---

## 3. First boot — set Wi-Fi over the serial console

The device has no default network. On first boot it waits for credentials on the
**serial console** (UART0 over the USB bridge, **115200 baud, 8-N-1**, prompt
`engine>`). Open a serial monitor (`idf.py monitor`, PuTTY, etc.) and:

```text
engine> wifi_set <ssid> <password>      # omit password for an open network
engine> wifi_connect                    # join now (also auto-joins on next boot)
engine> wifi_status                     # shows the assigned IP once connected
```

Credentials are stored in **NVS**, so the device rejoins automatically on every
later boot. Note the **IP address** from `wifi_status` — that's where the
wiresheet lives.

Handy during setup: **`wifi_scan`** lists nearby APs with channel, RSSI, auth
mode, and PHY — useful for confirming your SSID's band and security before
`wifi_set`.

---

## 4. Open the wiresheet

Point a browser on the same network at the device's IP, or at its mDNS name:

```
http://<device-ip>/
http://esp32.local/            # mDNS (default hostname)
```

The controller advertises itself over mDNS as **`esp32.local`** (an `_http._tcp`
service), so on most networks you can reach it by name without knowing the IP.
Change the hostname with the console `config` command; it persists in NVS.
mDNS needs multicast to work — some corporate/guest Wi-Fi blocks it, and a few
Windows setups resolve `.local` only intermittently; fall back to the IP there.

You get the full editor. The page also works offline from the device — all
assets are embedded in flash.

---

## 5. Build logic in the wiresheet

The window has a **library** (left), a **canvas** (centre), and a **property
panel** (right, appears when something is selected). The toolbar across the top
shows the firmware **version** next to the `ESP_Engine` name, and has the scan
controls and the **Program / Clear / Backup / Restore** buttons.

### Add objects
- **Drag** a type from the library onto the canvas, **or**
- **Right-click** the canvas to add one at the cursor.

The library is grouped **Inputs · Control · Outputs · BACnet**. Which types
appear can depend on the board (the pin dropdowns always reflect the flashed
chip, read from `/api/meta`).

### Wire slots
- A node shows only its **linkable** slots — `in` ports down the left, `out`
  ports down the right. Config values can't be wired, so they don't appear on
  the node; edit them in the property panel. This keeps even large objects
  (e.g. `CurveFit`, whose 15 x/y points are ~30 config fields) compact on the sheet.
- Drag from a **right-side (output) port** to a **left-side (input) port**.
- You don't need to be precise: as you drag near a **compatible** input it
  **snaps** to the nearest one — the target port turns **green** and the cursor
  becomes a **copy** cursor, so just release nearby to connect.
- Links are **type-checked**: bool→bool and float→float only.
- A link **copies** the source's `out` value into the destination's `in` each
  scan. **Right-click a link to delete it.**

> **Numeric safety:** divide-by-zero yields `0`, range maps (Reset,
> SequenceLinear) clamp out-of-range inputs, and any non-finite result
> (overflow, `0/0`) is forced to `0` before it reaches a link, the UI or BACnet.

### Edit properties — and the key distinction

Select an object to open the property panel. You can edit its **name** and its
**config/in slot** values (pins are dropdowns of valid GPIOs for your chip).

There are **two different ways a value reaches the device**, and they behave
differently:

| Action | What happens | Program button |
| --- | --- | --- |
| **Live slot edit** — change a value in the property panel | Written to the running engine **immediately** (`POST /api/slot`); takes effect on the next scan and is persisted | **stays disabled** — no re-program needed |
| **Structural edit** — add/delete an object, add/delete a link, move an object, rename, change scan rate, Clear, Restore | Changes the *sheet* but not yet the device | **enables** — press **Program** to push |

So tuning a setpoint, a pin, or a gain is instant; changing the *shape* of the
logic requires a **Program**. The Program button is **greyed out whenever the
sheet matches the device**, which is your at-a-glance "saved?" indicator.

One exception: an object you have **just added but not yet Programmed** doesn't
exist in the running engine, so a slot edit on it isn't written live (that would
hit *object not found*). The value is held on the sheet — the status shows
*edit saved · Program to apply* — and pushed to the device the next time you
press **Program**. Once the object is Programmed, its slot edits are live again.

### Scan rate and scan-time readout
- Set the **scan period** (ms) in the toolbar (10–60000 ms, default 50). Changing
  it is a structural edit — press Program to apply.
- The small **scan-time readout** next to it shows how long one real scan cycle
  actually takes, so you can tell how much headroom you have below the period.

### Program / Clear
- **Program** validates the whole sheet, persists it to NVS, and hot-swaps the
  running logic. On success the status shows *programmed ✓* and the button greys
  out.
- **Clear** blanks the canvas. The device keeps running its current program until
  you press **Program** on the empty sheet.

### Live monitor
Slot values stream from the device over a WebSocket (`/ws`, ~4 Hz) and overlay on
the ports, so you watch the logic run live. The view **auto-reconnects** if the
link drops (a 4 s watchdog bounds any stall), so you can leave it open.

### Backup / Restore
- **Backup** downloads the current sheet as `esp_engine_logic_<timestamp>.json`,
  tagged in its `meta` with the **chip** and **firmware version** it came from.
- **Restore** loads a `.json` file back into the editor. It's **checked against
  this board** first: every object type must exist on this chip and every pin
  must be valid for it; any mismatches are listed, and the confirm prompt shows
  the source chip/version vs. this board's, so you can see before loading.
  Restore is a structural change — review it, then press **Program**.

This makes logic portable (e.g. C6 ↔ S3) with a clear "will this run here?"
report before you commit it. Older backups without a version tag still restore
normally.

### User Library — reusable object groups

Below the type groups, the library has a **My Library** section for saving chunks
of a sheet you want to reuse — a PID loop and its scaling, a BACnet point cluster,
a cooling stage.

- **Save a group** — select the objects (and the links between them), then
  **＋ Save selection** (or **Ctrl+G**) and name it. The group — objects, their
  values, positions and the internal links — is stored in the **browser's**
  `localStorage`, so it's available on every controller you open from that
  browser (it's a design-time asset, not stored on any device).
- **Stamp a group** — drag its chip from My Library onto the canvas. It's placed
  **all-or-nothing**: the whole group is pre-checked against this chip's object
  limits and types first (if it won't fit, or uses a type this build lacks,
  nothing is placed), it keeps the objects' relative layout, gives them unique
  names, and recreates the internal links. A group saved on a **newer** firmware,
  or carrying a pin invalid on this chip, prompts a warning before it stamps.
- **Export / Import** the whole library as a `.json` file to move it between
  machines or share it with a colleague (**double-click** a group to rename, **✕**
  to delete).

The library panel's sections collapse, and the type-list / My-Library split is
drag-resizable; a floating **mini-map** (toggle in the toolbar) helps you navigate
a large sheet.

---

## 6. The dashboard

The wiresheet is the *engineering* view. The **dashboard** is the *operating*
view — a configurable screen that shows and controls your point values without
exposing the logic behind them. Switch between the two with the **Wiresheet |
Dashboard** toggle at the top left; the choice is remembered per browser.

A dashboard is built from **widgets**, each **bound to one object's slot** and
driven live from the same device. One dashboard is stored **on the device**, so
every phone, tablet and PC that opens the controller sees the same screen.

### Design vs. run

The dashboard toolbar has **Design**, a **theme** toggle (dark/light), and
**Save**.

- **Design** turns on a **widget palette** (left) and a **properties panel**
  (right). Click a palette item to add that widget; click a widget to select and
  configure it; **drag** one card onto another to reorder; **✕** removes it.
- Leave Design for **run mode** — widgets are live and interactive, with no
  editing.

### Bind a widget

Select a widget in Design mode and set, in the properties panel:
- **Title** — the card's label.
- **Bind to object . slot** — two dropdowns: pick the **object**, then one of its
  **slots**. The slot list is filtered to the widget's value type (a slider or
  gauge lists `float` slots; a toggle lists `bool` slots).
- **Width** (1–12 columns) and **Height** (px), plus **type-specific options**
  (gauge style and thresholds, slider min/max/step, chart series, dropdown
  choices, label font, …).

A widget bound to a **config** or **in** slot can **change** it; a widget bound to
an **out** slot is **display-only** (outputs are computed by the engine).

### The widgets

| Widget | Shows / does |
| --- | --- |
| **Text Label** | Static text — font size, weight, colour, italic, alignment. |
| **Slider** | An analog value with a filled track; drag to **write** it (min/max/step). |
| **Gauge** | An analog value as a **radial** arc, **half**-circle, or linear **bar**, with units and warn/bad threshold colours. |
| **Chart** | A live trend of up to **4** slots. The trace is buffered **in the browser** (no device historian), so history resets on reload. |
| **Toggle** | A boolean as an iOS-style **switch**, an **LED**, or a **button**; tap to **write**. |
| **Editable Value** | A numeric (or bool) readout; **click to edit** and write a new value. |
| **Dropdown** | Writes a slot from a fixed set — your own **value → label** choices, **True/False**, or **GPIO pins** (auto-filled with the valid pins for your chip when bound to a `pin` slot). |

### Live, writes and persistence

- **Live:** values stream over the same `/ws` as the wiresheet overlay. Widgets
  bound to **in/out** slots update continuously. A widget bound to a **config**
  slot (min, max, mode, pin, step) shows its current value when the dashboard
  opens and whenever you change it here.
- **Writes** go straight to the running engine (`POST /api/slot`) — exactly like a
  live slot edit on the wiresheet, effective on the next scan.
- **Save** writes the whole layout to **NVS** (`POST /api/dashboard`); it survives
  reboot and is shared by every client. Like **Program**, the **Save** button
  greys out when the stored dashboard matches what's on screen.

### Responsive

The layout is a 12-column grid: it keeps your design on desktop and tablet, and
**stacks every widget full-width on phones**. One dashboard works on all screen
sizes — no separate mobile layout to maintain.

### Backup / Restore

**Backup** now saves the dashboard alongside the wiresheet in the same `.json`
file, and **Restore** brings both back — press **Program** to apply the wiresheet
and **Save** to persist the dashboard. Older backups with no dashboard section
restore normally and leave the current dashboard untouched.

---

## 7. How the engine runs

- A FreeRTOS **scan task** runs **every object once per cycle** (default 50 ms)
  in the order **inputs → control → outputs**.
- A value propagates **one link-hop per scan**. **Feedback loops are allowed** —
  a value simply advances one stage each cycle.
- The **whole program** (objects, links, values, names, positions, scan period)
  is saved to **NVS** and **auto-runs on boot** — no browser needed to run.
- Capacity: up to **128 objects** and **300 links**. NVS is sized (~152 KB) so a
  full program (~45 KB JSON) persists with ample headroom.
- **Dual-core boards (S3, WROOM):** the scan runs **pinned to its own CPU core**
  while Wi-Fi, the web server and BACnet run on the other, so a burst of network
  traffic can't stretch the scan period — scan timing stays steady under load. On
  the single-core **C6** all tasks share the one core (behaviour unchanged); the
  scan still comfortably meets its period. The scan-time readout reflects this.

---

## 8. BACnet/IP

ESP_Engine includes a **BACnet/IP server** (ported pure-C stack) running on the
same Wi-Fi station. It is **off until you add a `BACnetServer` object** and press
Program.

Points exposed (instances **0–7** each, plus **AO 0–1** on WROOM):

| Point | Driven by | Direction |
| --- | --- | --- |
| **AI** Analog Input | `AnalogInput.aiInst` | engine → BMS (read-only) |
| **BI** Binary Input | `BinaryInput.biInst` | engine → BMS (read-only) |
| **BO** Binary Output | `BinaryOutput.boInst` | commandable (16-level priority) |
| **AO** Analog Output | `AnalogOutput.aoInst` (all chips) | commandable (16-level priority) |
| **AV** Analog Value | `BACnetAV` object | commandable (16-level priority) |
| **BV** Binary Value | `BACnetBV` object | commandable (16-level priority) |

- The **`BACnetServer`** object sets the **device instance, UDP port** (default
  47808), and vendor id; these apply when you **Program**.
- To publish an engine value, set the matching `*Inst` config slot on an
  input/output object (`-1` = don't publish).
- **`BACnetAV` / `BACnetBV` / `BinaryOutput` / `AnalogOutput`** are **commandable**:
  each has a 16-level BACnet priority array. Wire **`in1`/`in5`/`in16`** to command
  priorities 1/5/16 from the engine (an unwired input relinquishes that level, so a
  BMS write at e.g. priority 8 takes over). Each has a boolean **enable gate**
  **`en1`/`en5`/`en16`**: wire it to a condition to **release that priority at
  runtime** (gate false ⇒ NULL/relinquish) — something a value link alone can't do;
  leave it unwired and the priority behaves as before. `out` is the arbitrated
  effective value and `prio` shows which priority is driving it (0 = relinquished to
  `relinqDef`).

Check status over serial with **`bacnet_status`** (running state, device id,
ip:port, object count) or over HTTP at `GET /api/bacnet`. See
**[PICS.md](PICS.md)** for the full conformance statement.

---

## 9. Serial console reference

Prompt `engine>` on UART0, 115200 baud. Type `help` for the live list.

| Command | Description |
| --- | --- |
| `config` | Interactive setup: prompts for SSID, password and hostname, showing each present value (password shown only as `(set)`/`(none)`); press Enter to keep a value, or `-` to clear the password |
| `wifi_set <ssid> [password]` | Store Wi-Fi credentials in NVS (one-liner form) |
| `wifi_connect` | Connect now using stored credentials |
| `wifi_disconnect` | Disconnect from the network |
| `wifi_status` | Stored SSID, security, hostname, link state, IP |
| `wifi_scan` | Scan nearby APs (SSID / ch / RSSI / auth / PHY) |
| `wifi_erase` | Erase stored credentials |
| `prog_show` | Dump the current program as JSON |
| `prog_load "<json>"` | Load a program from JSON (serial form of `POST /api/program`; line limit ~1 KB) |
| `prog_clear` | Clear the program (empty sheet) |
| `prog_demo` | Load a built-in demo (pulses the onboard LED) |
| `prog_live` | Print current live slot values as JSON |
| `obj_count` | Number of loaded objects |
| `scan_period [ms]` | Get or set the scan period |
| `bacnet_status` | BACnet/IP server status |
| `help` | List all commands |

---

## 10. HTTP / WebSocket API

The wiresheet is built entirely on these endpoints; you can drive the device from
your own tools the same way. All JSON responses send `Access-Control-Allow-Origin: *`.

| Method & path | Purpose |
| --- | --- |
| `GET /api/meta` | Object-type catalog + valid pin lists + `chip` (drives the UI) |
| `GET /api/program` | Current program as JSON (objects, links, scan) |
| `POST /api/program` | Validate → persist → hot-swap a program (body ≤ 32 KB) |
| `POST /api/slot` | Live-edit one slot `{id, slot, value}` without reprogramming |
| `GET /api/dashboard` | Stored dashboard layout as JSON, or `{"widgets":[]}` if none |
| `POST /api/dashboard` | Persist the dashboard layout to NVS (body ≤ 64 KB) |
| `GET /api/bacnet` | BACnet server status (running, ip, port, instance, objects) |
| `GET /ws` | WebSocket stream of live slot values (~4 Hz) |

The **program JSON** shape (also what Backup saves):

```json
{
  "scan_ms": 50,
  "objects": [
    { "id": 1, "type": "Ramp", "name": "pulse", "x": 40, "y": 40,
      "slots": { "min": 0, "max": 150, "periodMs": 1500, "mode": 1, "enable": true } },
    { "id": 2, "type": "RgbLed", "name": "led", "x": 320, "y": 40,
      "slots": { "pin": 8, "num": 1, "r": 0, "g": 0, "b": 0 } }
  ],
  "links": [
    { "src": 1, "srcSlot": "out", "dst": 2, "dstSlot": "g" }
  ]
}
```

---

## 11. Board-specific notes

**Onboard RGB LED (`RgbLed` default pin)**
- **C6:** GPIO8. **S3:** GPIO48. **WROOM:** none — set `RgbLed.pin` to whatever
  external WS2812 data line you wire.
- **YD-ESP32-S3:** the onboard WS2812 is connected through an **open solder
  jumper marked "RGB"** on the back. If the LED stays dark on GPIO48, bridge that
  pad — the firmware is correct, the data line just isn't connected yet.

**Analog input**
- Channels aren't GPIO numbers except on the C6. The UI's pin dropdown always
  shows the valid GPIOs for your chip; the firmware maps GPIO → ADC1 channel
  internally. Input is 12-bit (0–4095) at 12 dB attenuation.

**Analog output**
- `AnalogOutput` is a commandable AO on every chip. On the **WROOM** its `pin`
  must be **25 or 26** (the two DAC channels) and the priority inputs
  (`in1`/`in5`/`in16`) carry a **0–255** DAC code applied to the DAC.
- On the **C6/S3** (no DAC) the `pin` slot is inert; `in1`/`in5`/`in16` carry the
  raw value, `out` mirrors the effective command, and `aoInst` ≥ 0 publishes it
  as a commandable BACnet **AO** point.

**Flashing offsets** (for the flasher / manual `esptool`): bootloader at **0x0**
on C6/S3 and **0x1000** on WROOM; partition table at **0x8000**; app at
**0x30000**.

---

## 12. Troubleshooting

| Symptom | Likely cause / fix |
| --- | --- |
| Device never gets an IP | Wrong band/security — run `wifi_scan` and confirm the SSID is 2.4 GHz and the auth mode you expect. If the SSID is visible but auth keeps failing, check the **router isn't MAC-filtering** the board. |
| `wifi_status` shows connected but page won't load | You're on a different subnet/VLAN than the device, or a client-isolation ("AP isolation") setting is blocking peer traffic. |
| Onboard LED won't light (S3) | Bridge the **"RGB" solder jumper** (see §11). Confirm `RgbLed.pin` = 48. |
| `AnalogOutput` drives no voltage on C6/S3 | Expected — only the WROOM has a DAC. On the C6/S3 it still works as a commandable BACnet **AO** point (`out`/`prio` and the priority array), just with no physical pin. |
| Live monitor freezes | It self-recovers (4 s watchdog + auto-reconnect). If it persists, reload the page; the engine keeps running regardless. |
| Program rejected | The status line / `POST /api/program` error names the reason **and the offending object** (e.g. `pin is not a valid digital GPIO on this chip on "BinaryOutput" (id 5, slot pin=23)`). Common causes: a pin invalid on this chip (often after restoring a backup from another board), a duplicate name, too many objects/links, or a duplicate BACnet instance. |
| Saved program gone after flashing | A full erase or a partition-table change wipes NVS. Use `app-flash` to keep it, and **Backup** your logic first. |

---

*Companion docs: [Object Guide](OBJECT_GUIDE.md) · [BACnet PICS](PICS.md) · [README](../README.md)*
