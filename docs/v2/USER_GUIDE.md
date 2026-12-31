# ESP_Engine — User Guide

ESP_Engine is a small **Niagara-style control engine** for the ESP32-S3 and Windows, configured
from a browser **wiresheet**. You drag function-block *objects* onto a sheet and
wire their slots together — each change applies to the running engine immediately —
and the device keeps running that logic on a fixed scan, standalone and straight
from flash, with no PC or browser attached afterward. It also exposes its points
over **BACnet/IP** so a building-management system can read and command them, can
share live values with **other ESP_Engine units** on the network, and a built-in
**dashboard** gives operators a configurable screen to watch and control those
points from any phone, tablet or PC.

This guide covers installing, setting up, and operating the device. For the
details of every function block, see the companion **[Object Guide](OBJECT_GUIDE.md)**.
For the BACnet conformance statement, see **[PICS.md](PICS.md)**. For a plain-language
walkthrough of locking a unit with a password, see the
**[Device Token Guide](DEVICE_TOKEN_GUIDE.md)**.

---

## 1. Supported board

ESP_Engine 2.0.0 and later run on the **ESP32-S3**, on the WROOM-1 **N16R8** module (16 MB
flash, 8 MB octal PSRAM). The last release for the **ESP32-C6** and **ESP32-WROOM** is
[v1.8.3](https://github.com/hoonchiat/ESP_Engine/releases/tag/v1.8.3), with its own
[1.x documentation](../v1/README.md).

| Target | `idf.py` target | Onboard RGB LED | ADC input GPIOs |
| --- | --- | --- | --- |
| **ESP32-S3** | `esp32s3` | WS2812 on **GPIO48** (see note) | 1, 2, 4–10 |

- The ESP32-S3 has no DAC. The **`AnalogOutput`** object is a commandable **BACnet AO**;
  its `pin` is unused.
- **Moving a program from a C6 or WROOM:** take a **Backup** there and **Restore** it on the
  S3. The report lists any pin the S3 does not have. Set those pins to −1 in the old
  unit's wiresheet, back up again, restore, then pick the new pins on the S3.
- On many **YD-ESP32-S3** boards the onboard WS2812 data line is wired through an
  **open solder jumper labelled "RGB"** — you must bridge that pad for the LED to
  light. See [§11 Board-specific notes](#11-board-specific-notes).

---

## 2. Install the firmware

### Option A — Web flasher (no toolchain)

A single web page holds the firmware and writes it over USB. It works offline.

1. Download **`ESP_Engine-flasher.html`** from the
   [2.5.0 release](https://github.com/hoonchiat/ESP_Engine/releases/tag/v2.5.0) and open it in **desktop
   Chrome or Edge** (Firefox, Safari and phones cannot reach the serial port).
2. **Provisioning** — for a new board, enter the Wi-Fi details and a
   [device token](DEVICE_TOKEN_GUIDE.md), or untick it and set them later (§3).
3. **Connect** — plug the board in over USB, click connect, pick the serial port. The flasher
   checks that it is an ESP32-S3 and shows which version it has.
4. **Flash** — choose one, then don't unplug until it says *done*:

   | | For | What stays |
   | --- | --- | --- |
   | **Update and keep** | A board that already runs 2.x | Program, settings, Wi-Fi and token |
   | **Erase everything** | A new board, a board with 1.x, or to start again | Nothing |

   *Update and keep* is chosen for you when the board allows it. The flasher reads back
   what it wrote and compares it.

> **Press Backup first** in the web page of a unit that is in use, also for an update.
> **Upgrading from 1.x?** Backup, *Erase everything*, set Wi-Fi again, then **Restore** the file.

### Option B — Build from source (ESP-IDF v5.4.x)

```powershell
. C:\esp\v5.4.4\esp-idf\export.ps1
idf.py set-target esp32s3
idf.py build
idf.py -p COM7 flash monitor     # use your board's COM port
```

- `idf.py set-target` triggers a full clean rebuild (~4 min); re-running it for
  the *same* target is a no-op.
- To update firmware **without erasing** the saved program and Wi-Fi creds, use
  `idf.py -p COMx app-flash` (an ordinary `flash` that doesn't change the
  partition table also keeps NVS).

### No board? Run it on Windows

The same engine and web page run on a Windows 11 PC: download
**`ESP_Engine-win64-2.5.0.zip`** from the same release, unzip it and start `ESP_Engine.exe`.
See the [Windows guide](../../port/win/README.md).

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
Change the hostname with the console command `host <name>` or `config`; it persists in NVS.
mDNS needs multicast to work — some corporate/guest Wi-Fi blocks it, and a few
Windows setups resolve `.local` only intermittently; fall back to the IP there.

You get the full editor. The page also works offline from the device — all
assets are embedded in flash.

---

## 5. Build logic in the wiresheet

The window has a **library** (left), a **canvas** (centre), and a **property
panel** (right, appears when something is selected). The toolbar across the top
shows the firmware **version** next to the `ESP_Engine` name, and has the scan
controls and the **Clear / Undo / Redo / Backup / Restore** buttons.

**Light or dark, and text size.** The half-filled circle in the toolbar switches the whole
page between dark and light. The **Aa** list next to it sets the text size, from 85% to
150%; on the canvas the objects grow with their text, and stay where you placed them. Each
browser remembers its own choice.

### Add objects
- **Drag** a type from the library onto the canvas, **or**
- **Right-click** the canvas to add one at the cursor.

The library is grouped **Scripts · Inputs · Control · Outputs · BACnet**. Which types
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

### Edit properties

Select an object to open the property panel. You can edit its **name** and its
**config/in slot** values (pins are dropdowns of valid GPIOs for your chip).

**Every edit is live.** Changing a value in the property panel is written to the
running engine **immediately** (`POST /api/slot`), and so are **structural** changes
— adding or deleting an object or link, moving, renaming, and changing the scan rate
(`POST /api/edit`). There is **no Program step**: the sheet always reflects what the
device is running, and each change is validated and persisted to NVS as it happens.
A rejected change (e.g. a pin invalid on this chip) is reported on the status line
and leaves the device unchanged. To take back a mistake, use **Undo** (below).

### Formula object — type a math expression

Add a **Formula** object (Control group) to compute `out = f(X, Y, Z, W)` from four
float inputs. Wire `X`, `Y`, `Z`, `W` from other objects (or type constants into the
unwired ones), and type the expression in the property panel's **formula** field. A badge shows
`compiled ✓` when it's accepted, or the reason and the **column** of the error when it
isn't — a rejected expression leaves the previously accepted one running.

- **Variables** `X Y Z W` (case-insensitive) plus four property-panel-tunable constants
  `a` `b` `c` `d` (reusable anywhere in the expression); built-in **constants** `pi` `e`.
- **Operators** `+ - * / % ^` and unary `-`; **comparisons** `< > <= >= == !=` give
  `1`/`0`, so they pair with `if(...)`.
- **Functions:** `abs sqrt sin cos tan asin acos atan exp ln log10 floor ceil round
  sign` (1 arg), `min max pow atan2 mod` (2 args), `clamp(v,lo,hi)` and `if(cond,a,b)`
  (3 args). Trig is in **radians**.
- Examples: `X*Y + Z` · `(X+Y+Z)/3` · `clamp(X,0,100)` · `if(X>Y,X,Y)` · `X*9/5+32` ·
  `sqrt(X*X + Y*Y)`.

The expression is **compiled once** and re-evaluated only when an input changes, so it
adds almost nothing to the scan. Division or `mod` by zero gives `0`, and other math
edge cases are guarded so a formula can never fault the scan. See the
**[Formula Guide](FORMULA_GUIDE.md)** (and the [Object Guide](OBJECT_GUIDE.md) → *Formula*)
for the full syntax, the params `a`–`d`, and the limit-guard table.

### Script object — write your own block

1. In the library, under **Scripts**, click **+ New script**. The editor opens beside the sheet.
2. Declare the slots at the top (`input`, `output`, `config`) and write what happens in
   `loop()`, which runs in every scan:

   ```c
   input  float RoomTemp = 22;
   output bool  Fan;
   config float Limit = 25;

   loop() {
     Fan = RoomTemp > Limit;
   }
   ```
3. Try it in the **Test** tab. Then press **Save** to run it on the controller, and wire its ports.

The **AI** tab writes or changes the text for you. The editor colours the text, suggests words and names, marks mistakes and shows live values.
You can use one script in many objects, each with its own settings. See the
**[Script Guide](SCRIPT_GUIDE.md)**, 25 [examples to copy](SCRIPT_EXAMPLES.md) and the
[language reference](SCRIPT_LANGUAGE.md) with all [functions](SCRIPT_FUNCTIONS.md).

### Describe it to the AI

1. Press **AI** and choose an AI service in **Settings**. The first time, it needs a key,
   or choose **Copy and paste** to use a free chat account.
2. Describe an application or a change, such as "fan coil unit with a condensate switch"
   or "raise the unoccupied cooling setpoint by 1 degree". For a new application the page
   first asks for **metric or imperial units**.
3. If your request leaves things open, you first get the I/O list and the choices to make.
   Choose, then press **Build it**.
4. The result is checked and simulated, then shown as **Not live yet**, with every change
   and what each test does. Read them: the AI wrote the tests itself and can miss
   something you asked for. Type a correction if it did.
5. **Put it live** sends it to the controller. The engine does not restart. **Undo**
   reverses it, **Discard** drops it.

This AI works with objects. The text of a script has [its own AI](SCRIPT_GUIDE.md#10-let-the-ai-write-it), in the script editor.

The request and the whole wiresheet go to the AI service. Setup, limits and
many examples: [AI User Guide](AI_GUIDE.md).

### ASHRAE check

**ASHRAE** at the top lists which control items of the ASHRAE standards the program has, which are missing, and which the
engineer must decide. It needs no AI service. See the [Fault Guide](FAULT_GUIDE.md#8-the-ashrae-check).

### Cut, copy, paste & duplicate
- **Rubber-band** drag selects several objects; click one to select it.
- **Right-click** the canvas for **Cut / Copy / Paste / Duplicate**, plus the
  **Objects** and **My Library** submenus (add a new object, or stamp a saved
  group). These act on the whole current selection.
- Keyboard: **Ctrl+X** cut · **Ctrl+C** copy · **Ctrl+V** paste · **Del** delete.
  Pasted or duplicated objects get unique names, and an input/output object comes
  in with its pin **unset (−1)** so a duplicate pin or BACnet instance never blocks
  the paste — set the pin afterwards. A pin of **−1 disables** that object.

### Undo / redo
- **Undo** (**Ctrl+Z**) and **Redo** (**Ctrl+Y** or **Ctrl+Shift+Z**), or the two
  toolbar buttons, reverse recent changes — up to **2 steps**.
- The wiresheet and the dashboard keep **separate** undo buffers; undo always
  applies to the view you're in. The buttons grey out when there's nothing to do.

### Scan rate and scan-time readout
- Set the **scan period** (ms) in the toolbar (10–60000 ms, default 50); the change
  applies immediately.
- The small **scan-time readout** next to it shows how long one real scan cycle
  actually takes, so you can tell how much headroom you have below the period.

### Clear
- **Clear** blanks the sheet **and the device** (an immediate edit like any other).
  Clear by mistake? **Undo** brings the logic back.

### Live monitor
Slot values stream from the device over a WebSocket (`/ws`, ~4 Hz) and overlay on
the ports, so you watch the logic run live. The view **auto-reconnects** if the
link drops (a 4 s watchdog bounds any stall), so you can leave it open.

### Backup / Restore
- **Backup** downloads one file, `esp_engine_logic_<timestamp>.json`, tagged in its `meta` with
  the **chip** and **firmware version** it came from.
- **Restore** loads a `.json` file back into the editor. It's **checked against
  this board** first: every object type must exist on this chip and every pin
  must be valid for it; any mismatches are listed, and the confirm prompt shows
  the source chip/version vs. this board's, so you can see before loading.
  Loading a backup applies it to the device immediately — review the report first.

This makes logic portable between units, with a clear "will this run here?"
report before you commit it. Older backups without a version tag still restore
normally.

**What is in which file**

| | **Backup** (toolbar) | **Export** in My Library |
| --- | --- | --- |
| Wiresheet and dashboard | Yes | No |
| Scripts | All in the **Scripts** list, used or not | Those of the objects in your groups |
| My Library groups | No | All of them |
| Loading it | **Replaces** the whole wiresheet and all scripts | **Adds** the groups to My Library |
| Use it to | Keep a full copy of one unit | Share parts with other units and people |

To keep everything, save both files. Neither has script text that you have not saved, the totals counted in
[`retain` variables](SCRIPT_GUIDE.md#7-what-is-kept-and-when), Wi-Fi settings, the device token, or the AI key and conversation.

### User Library — reusable object groups

Below the type groups, the library has a **My Library** section for saving chunks
of a sheet you want to reuse — a PID loop and its scaling, a BACnet point cluster,
a cooling stage.

- **Save a group** — select the objects (and the links between them), then
  the **Save** icon beside **My Library** (or **Ctrl+G**) and name it. The group holds the objects,
  their values, positions and internal links, and the text of their scripts, as they are at that moment. To
  update a group, save it again under the same name.
- **Where it is kept** — in this browser, separately for each address that you open. It is not on
  the device. A unit at another address starts with an empty library: use Export and Import.
- **Stamp a group** — drag its chip from My Library onto the canvas. It's placed
  **all-or-nothing**: the whole group is pre-checked against this chip's object
  limits and types first (if it won't fit, or uses a type this build lacks,
  nothing is placed), it keeps the objects' relative layout, gives them unique
  names, and recreates the internal links. A group saved on a **newer** firmware,
  or carrying a pin invalid on this chip, prompts a warning before it stamps.
- **Export / Import** (the down and up arrows) — the whole library as a `user_library_<timestamp>.json` file, to
  take it to another unit or browser or to share it with a colleague. Import adds to the groups that are there.
- **Double-click** a group to rename it, **✕** to delete it.

To share a script, see [Share a script](SCRIPT_GUIDE.md#share-a-script).

The library panel's sections collapse, and the type-list / My-Library split is
drag-resizable; a floating **mini-map** (toggle in the toolbar) helps you navigate
a large sheet.

### Network data sharing — read or write another unit

A unit can read and write a **live slot on another ESP_Engine unit** on the same
network. In the wiresheet this is four objects:

- **RemoteAnalogInput** / **RemoteBinaryInput** — pull a peer's value into local
  logic. `out` tracks the peer's slot (float or bool); `online` shows reachability.
- **RemoteAnalogOutput** / **RemoteBinaryOutput** — drive a point on a peer. Wire a
  value to `in`; it's written to the peer while `enable` is true.

Select a Remote object and its property panel shows a **Device → Object → Slot**
picker instead of the raw fields:

1. **Device** — pick a peer from the list, or **Add IP…** to enter one by hand.
   Peers are discovered automatically by **mDNS**; a manually added IP is **saved on
   the device**, so it appears on every view and browser. Picking the peer reads its
   program to fill the next two steps.
2. **Object** — choose one of the peer's objects.
3. **Slot** — choose the slot to read (any) or to write (a `config`/`in` slot).

The device does the talking — reads ride a persistent WebSocket to the peer's live
stream and writes go to the peer's `/api/slot` — so it runs **off the scan**, and an
unreachable peer never stretches your scan period (`out` holds its last value and
`online` goes false). The binding is stored by **IP**, so if a peer's DHCP address
changes, re-pick it. Dashboard widgets can bind to a peer the same way (see **§6**).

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

The dashboard toolbar has **Design** and **Save**. Switching between light and dark here
also changes the dashboard's own style; press **Save** to make that the style for browsers
that have not chosen one.

- **Design** turns on a **widget palette** (left) and a **properties panel**
  (right). Click a palette item to add that widget; click a widget to select and
  configure it; **drag** one card onto another to reorder; **✕** removes it.
- Leave Design for **run mode** — widgets are live and interactive, with no
  editing.

### Bind a widget

Select a widget in Design mode and set, in the properties panel:
- **Title** — the card's label.
- **Device** — leave as *this device*, or pick a **peer unit** to bind the widget
  to a remote object/slot (same picker as the wiresheet). Read widgets show the
  peer's value and write widgets send to it; the device relays both, so the browser
  makes no cross-origin calls.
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
  reboot and is shared by every client. The **Save** button greys out when the
  stored dashboard matches what's on screen.

### Responsive

The layout is a 12-column grid: it keeps your design on desktop and tablet, and
**stacks every widget full-width on phones**. One dashboard works on all screen
sizes — no separate mobile layout to maintain.

### Backup / Restore

**Backup** saves the dashboard alongside the wiresheet in the same `.json`
file, and **Restore** brings both back — the wiresheet applies to the device
immediately, and **Save** persists the dashboard. Older backups with no dashboard
section restore normally and leave the current dashboard untouched.

---

## 7. How the engine runs

- A FreeRTOS **scan task** runs **every object once per cycle** (default 50 ms) in a
  **deterministic topological order** — each object runs *after* the objects that feed
  it. A feed-forward chain therefore settles in **one scan** (not one link-hop per
  scan), and the order is reproducible, independent of the order you added the objects
  and links.
- **Feedback loops are allowed.** The engine detects the cycle and carries the
  back-edge's value over from the previous scan. `GET /api/exec` shows the resolved
  execution order and any back-edges.
- The **whole program** (objects, links, values, names, positions, scan period)
  is saved to **NVS** and **auto-runs on boot** — no browser needed to run.
- Capacity: up to **128 objects** and **300 links**. NVS is sized (~152 KB) so a
  full program (~45 KB JSON) persists with ample headroom.
- **Two CPU cores:** the scan runs **pinned to its own CPU core**
  while Wi-Fi, the web server and BACnet run on the other, so a burst of network
  traffic can't stretch the scan period — scan timing stays steady under load. The scan-time readout reflects this.

---

## 8. BACnet/IP

ESP_Engine includes a **BACnet/IP server** (ported pure-C stack) running on the
same Wi-Fi station. It is **off until you add a `BACnetServer` object** to the
sheet.

Points exposed: **AI** and **BI** instances **0–15**, the others **0–7**:

| Point | Driven by | Direction |
| --- | --- | --- |
| **AI** Analog Input | `AnalogInput.aiInst`, `UniversalInput.aiInst` | engine → BMS (read-only) |
| **BI** Binary Input | `BinaryInput.biInst`, `UniversalContact.biInst` | engine → BMS (read-only) |
| **BO** Binary Output | `BinaryOutput.boInst`, `BoardBinaryOutput.boInst` | commandable (16-level priority) |
| **AO** Analog Output | `AnalogOutput.aoInst`, `BoardAnalogOutput.aoInst` | commandable (16-level priority) |
| **AV** Analog Value | `BACnetAV` object | commandable (16-level priority) |
| **BV** Binary Value | `BACnetBV` object | commandable (16-level priority) |
| **MSV** Multi-state Value | read by a `Supervisor` object | the mode that the BMS writes, see the [Supervisor Guide](SUPERVISOR_GUIDE.md) |

- The **`BACnetServer`** object sets the **device instance, UDP port** (default
  47808), and vendor id; these apply as soon as you edit them.
- To publish an engine value, set the matching `*Inst` config slot on an
  input/output object (`-1` = don't publish).
- **`BACnetAV` / `BACnetBV` / `BinaryOutput` / `AnalogOutput`** are **commandable**:
  each has a 16-level BACnet priority array. Wire **`in1`/`in5`/`in16`** to command
  priorities 1/5/16 from the engine. A priority commands only when its input is
  **wired** *and* its **enable gate** **`en1`/`en5`/`en16`** is **true** — the gates
  **default true**, so wiring an input commands as you'd expect. Drive an enable gate
  from a condition to **release that priority at runtime** (gate false ⇒
  NULL/relinquish) — something a value link alone can't do; a BMS write at e.g.
  priority 8 then takes over. `out` is the arbitrated effective value and `prio`
  shows which priority is driving it (0 = relinquished to `relinqDef`).

### Change-of-Value (COV)

A BMS can **subscribe** to any point (`SubscribeCOV`) and the unit **pushes an
`UnconfirmedCOVNotification`** rather than making the client poll: one immediately on
subscribe, then one whenever the value changes significantly — for analog points by
at least the point's **`COV_Increment`** (a writable BACnet property, default
**0.1**), for binary points on any change, plus any status-flag change. The
subscription's lifetime counts down (capped at 24 h; a 0/absent lifetime defaults to
1 h), and subscribing again with neither a confirmed flag nor a lifetime **cancels**
it. Up to **16** subscriptions at once, and notifications run on the network core so
they don't stretch the control scan.

Check status over serial with **`bacnet_status`** (running state, device id,
ip:port, object count) or over HTTP at `GET /api/bacnet`. See
**[PICS.md](PICS.md)** for the full conformance statement.

Each analog point (**AI/AO/AV**) also carries a configurable engineering **Units**
(BACnet property 117) — pick it from the object's `units` dropdown on the sheet (common
HVAC / chiller / BMS units, metric and imperial; read-only over BACnet). See the
[Object Guide](OBJECT_GUIDE.md) for the full unit list. It is only a label, with one exception: a
temperature sensor on a `UniversalInput` reads in °F when its `units` is °F.

---

## 9. Serial console reference

Prompt `engine>` on UART0, 115200 baud. Type `help` for the live list.

| Command | Description |
| --- | --- |
| `config` | Interactive setup: prompts for SSID, password, hostname and the BACnet password that restart and silence need, showing each present value (password shown only as `(set)`/`(none)`); press Enter to keep a value, or `-` to clear a password |
| `host [name]` | Show or set the hostname |
| `auth` | Is a [device token](DEVICE_TOKEN_GUIDE.md) set? `auth set <token>` sets it, `auth clear` removes it |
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
| `heap` | Free memory |
| `help` | List all commands |

---

## 10. HTTP / WebSocket API

The wiresheet is built entirely on these endpoints; you can drive the device from
your own tools the same way. Pages from another local address can only read `/api/meta`,
`/api/program` and `/api/slotval`. Changes can get `401` (device token missing or wrong), `403` (from
another page, or the unit was opened by an outside name), `413` (too large) or `429` (too many);
see [Security](SECURITY.md).

| Method & path | Purpose |
| --- | --- |
| `GET /api/status` | Wi-Fi name and state, IP address, free memory, chip and seconds since the start |
| `GET /api/meta` | Object-type catalog + valid pin lists + `chip` (drives the UI) |
| `GET /api/program` | Current program as JSON (objects, links, scan, and `rev`, a number that changes with every program change) |
| `GET /api/exec` | Resolved per-scan execution order (id + name) + any feedback back-edges |
| `POST /api/program` | Validate → persist → hot-swap a whole program (body ≤ 64 KB) |
| `POST /api/program?keep=1&rev=N` | The same, but objects with the same `id` and type keep their timers, PID state and outputs. `rev` is optional: 409 if the program has changed since `N` |
| `POST /api/edit` | Apply one incremental edit: add/del object, add/del link, move, rename, scan |
| `POST /api/slot` | Live-edit one slot `{id, slot\|idx, value}` without reprogramming |
| `POST /api/expr` | Change a Formula object's expression `{id, expr}` |
| `GET /api/scripts` | Every script with its slots |
| `GET /api/script?id=N` | Live variables, print log and fault of a script object |
| `POST /api/script` | Add, change, rename or delete a script; see the [Script Guide](SCRIPT_GUIDE.md#12-api) |
| `POST /api/board` | What a board input reads, until the board exists: `{"ui":[ch, value]}` (`null` = sensor fault) or `{"contact":[ch, true]}` |
| `POST /api/relay` | Windows only, and only from the same PC: sends an AI request to OpenCode. `{"key", "body"}` answers `{"id"}`; then `{"id"}` until `"done"` is true |
| `GET /api/dashboard` | Stored dashboard layout as JSON, or `{"widgets":[]}` if none |
| `POST /api/dashboard` | Persist the dashboard layout to NVS (body ≤ 64 KB) |
| `GET /api/slotval` | Read one live slot: `?id=<id>&idx=<n>` or `&slot=<name>` (peer reads) |
| `GET /api/peers` | Discovered (mDNS) + saved manual peer units on the LAN |
| `POST /api/peers` | Add or remove a saved manual peer `{op:"add"\|"del", ip, name?}` |
| `POST /api/peersubs` | Register the dashboard's peer subscriptions (the device fetches them) |
| `POST /api/peerwrite` | Relay a dashboard write to a peer's slot `{ip, id, idx, value}` |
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
      "slots": { "pin": 48, "num": 1, "r": 0, "g": 0, "b": 0 } }
  ],
  "links": [
    { "src": 1, "srcSlot": "out", "dst": 2, "dstSlot": "g" }
  ]
}
```

With scripts there is also `"scripts": [{ "name": "RunHours", "src": "..." }]`, and an object that uses one has the type
`"Script:RunHours"`. Backup adds `meta` and the dashboard.

---

## 11. Board-specific notes

**Onboard RGB LED (`RgbLed` default pin)**
- GPIO48.
- **YD-ESP32-S3:** the onboard WS2812 is connected through an **open solder
  jumper marked "RGB"** on the back. If the LED stays dark on GPIO48, bridge that
  pad — the firmware is correct, the data line just isn't connected yet.

**Analog input**
- Channels aren't GPIO numbers. The UI's pin dropdown always
  shows the valid GPIOs for the chip; the firmware maps GPIO → ADC1 channel
  internally. Input is 12-bit (0–4095) at 12 dB attenuation.

**Analog output**
- `AnalogOutput` is a commandable AO. There is no DAC, so its `pin` slot is unused;
  `in1`/`in5`/`in16` carry the raw value, `out` mirrors the effective command, and `aoInst` ≥ 0 publishes it
  as a commandable BACnet **AO** point.

**Board points (UI, AO, DO)**
- `UniversalInput`, `UniversalContact`, `BoardAnalogOutput` and `BoardBinaryOutput` are for
  a 16 UI / 8 AO / 8 DO board that is not designed yet. Select an input block and type what
  it should read, a temperature in °C or °F as its `units` say; outputs show their value but drive no terminal. A restart clears the
  typed readings. Use the GPIO objects for real pins.

**Flashing offsets** (for the flasher / manual `esptool`): bootloader at **0x0**;
partition table at **0x8000**; app at
**0x30000**.

---

## 12. Troubleshooting

| Symptom | Likely cause / fix |
| --- | --- |
| Device never gets an IP | Wrong band/security — run `wifi_scan` and confirm the SSID is 2.4 GHz and the auth mode you expect. If the SSID is visible but auth keeps failing, check the **router isn't MAC-filtering** the board. |
| `wifi_status` shows connected but page won't load | You're on a different subnet/VLAN than the device, or a client-isolation ("AP isolation") setting is blocking peer traffic. |
| The page opens in one browser but not in another, or shows an error that names a proxy, such as `400 Bad Request` with `nghttpx` | That browser sends the page through a proxy, usually a VPN or proxy extension, which cannot reach a unit on your own network. Turn the extension off, or add the unit's IP address to the addresses it leaves alone. Use `http://`, not `https://`. |
| Onboard LED won't light (S3) | Bridge the **"RGB" solder jumper** (see §11). Confirm `RgbLed.pin` = 48. |
| `AnalogOutput` drives no voltage | Expected — the ESP32-S3 has no DAC. It still works as a commandable BACnet **AO** point (`out`/`prio` and the priority array), just with no physical pin. |
| A block shows `fault=T` | A `UniversalInput` has no reading yet: select it and type one (see §11). A `Psychrometric` has a temperature, humidity or altitude out of its range. A script object was stopped for a mistake: open the script, the **Live** tab gives the line and the reason. |
| A temperature is far too high after an update, such as 163 instead of 73 | The program converts °C to °F itself, and a `UniversalInput` with `units` °F now does that too. Remove the conversion. |
| A BMS cannot find the controller | The sheet has no **BACnetServer** object. Add one, and give each controller its own `instance`. See §8. |
| The AI says a model is busy or at its limit | Common with a free Gemini key. Your request and choices are kept: press **Try again** later. See the [AI User Guide](AI_GUIDE.md#9-problems-and-answers). |
| Live monitor freezes | It self-recovers (4 s watchdog + auto-reconnect). If it persists, reload the page; the engine keeps running regardless. |
| An edit or restore is rejected | The status line (and the `POST /api/edit` / `POST /api/program` error) names the reason **and the offending object** (e.g. `pin is not a valid digital GPIO on this chip on "BinaryOutput" (id 5, slot pin=23)`). The device is left unchanged. Common causes: a pin invalid on this chip (often after restoring a backup from another board), a duplicate name, too many objects/links, or a duplicate BACnet instance. |
| Saved program gone after flashing | A full erase or a partition-table change wipes NVS. Use **Update and keep** in the web flasher or `app-flash` to keep it, and **Backup** your logic first. |

---

*Companion docs: [AI User Guide](AI_GUIDE.md) · [Supervisor Guide](SUPERVISOR_GUIDE.md) · [Ventilation Guide](VENTILATION_GUIDE.md) · [VAV Guide](VAV_GUIDE.md) · [Fault Guide](FAULT_GUIDE.md) · [Script Guide](SCRIPT_GUIDE.md) · [Object Guide](OBJECT_GUIDE.md) · [Formula Guide](FORMULA_GUIDE.md) · [Control Engine](CONTROL_ENGINE.md) · [BACnet Priority](PRIORITY_GUIDE.md) · [BACnet PICS](PICS.md) · [README](../../README.md)*
