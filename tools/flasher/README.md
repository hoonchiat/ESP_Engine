# ESP_Engine Web Flasher

A single self-contained HTML page that flashes **ESP_Engine** onto an
**ESP32-C6**, **ESP32-WROOM** (classic ESP32) or **ESP32-S3** over USB, from the
browser. You pick a firmware **version**, then it **reads the connected chip and
flashes the matching build**. The firmware and the flashing engine
([esptool-js](https://github.com/espressif/esptool-js)) are embedded, so it works
fully offline.

## Using it

1. Open **`ESP_Engine-flasher.html`** in **desktop Chrome or Edge** (Web Serial
   is Chromium-only).
   - If the browser blocks serial from a local file, serve it:
     `python -m http.server 8777` then open `http://localhost:8777/ESP_Engine-flasher.html`.
2. **Choose firmware** — pick the **version** from the dropdown (newest first);
   the chip tiles below update to the builds available for that version.
3. **Connect** — plug in the board, click connect, pick its serial port. The tool
   reads the chip and **auto-selects the matching build** for the chosen version
   (it still lets you flash a mismatch, with a warning).
4. **Erase & Flash** — full-chip erase then write; the board reboots.
   After flashing, set Wi-Fi on the serial console (`wifi_set <ssid> <pass>`),
   then open the device IP for the wiresheet.

## Rebuilding after a firmware change

Firmware is staged under **`fw/<version>/<chip>/`** (`chip` = `c6` | `esp32` |
`s3`), each folder holding `bootloader.bin`, `partition-table.bin` and
`ESP_Engine.bin`. Build each target and stage its three binaries, then regenerate
the page. For example, for **v1.0.0**:

```
idf.py set-target esp32c6 ; idf.py build   # -> fw\1.0.0\c6\
idf.py set-target esp32    ; idf.py build   # -> fw\1.0.0\esp32\
idf.py set-target esp32s3  ; idf.py build   # -> fw\1.0.0\s3\
#   copy build\bootloader\bootloader.bin, build\partition_table\partition-table.bin,
#        build\ESP_Engine.bin  into each fw\1.0.0\<chip>\
powershell -ExecutionPolicy Bypass -File .\build.ps1
```

(`scratchpad\build_all_targets.ps1` from the session automates the three builds +
staging.) **`build.ps1` auto-discovers every `fw/<version>/` folder** and lists
them in the dropdown, newest first — so a **future release just adds a new folder**
(e.g. `fw\1.1.0\c6\`, `fw\1.1.0\esp32\`, `fw\1.1.0\s3\`) and reruns `build.ps1`.
No code change needed to offer a new version.

Files here:
- `flash-template.html` — the UI + flashing logic (version dropdown + chip tiles).
- `esptool.mjs` — the esptool-js bundle.
- `build.ps1` — base64-embeds the staged binaries + esptool into the template.

The generated `ESP_Engine-flasher.html` and the `fw/` binaries are **gitignored**
(build artifacts). Chip bootloader offsets: C6/S3 @0x0, WROOM @0x1000;
partition-table @0x8000, app @0x30000 (see `partitions.csv`).
