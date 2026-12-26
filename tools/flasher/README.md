# ESP_Engine Web Flasher

A single self-contained HTML page that flashes **ESP_Engine** onto an
**ESP32-S3** over USB, from the browser. It can also offer 1.x firmware for the
**ESP32-C6** and **ESP32-WROOM** (last release: 1.8.3). You pick a firmware **version**, then it **reads the connected chip and
flashes the matching build**. The firmware and the flashing engine
([esptool-js](https://github.com/espressif/esptool-js)) are embedded, so it works
fully offline.

## Using it

1. Download **`ESP_Engine-flasher.html`** from the
   [release](https://github.com/hoonchiat/ESP_Engine/releases/tag/v2.1.0) and open it in **desktop Chrome or Edge** (Web Serial
   is Chromium-only).
   - If the browser blocks serial from a local file, serve it:
     `python -m http.server 8777` then open `http://localhost:8777/ESP_Engine-flasher.html`.
2. **Choose firmware** — the release holds **2.1.0**. A page built with several versions
   lists them newest first, and the chip tiles below update to the builds available for that version.
3. **Connect** — plug in the board, click connect, pick its serial port. The tool
   reads the chip and **auto-selects the matching build** for the chosen version
   (it still lets you flash a mismatch, with a warning).
4. **Erase & Flash** — full-chip erase then write; the board reboots. This wipes the saved
   program and Wi-Fi details, so take a **Backup** from the unit's web page first.
   After flashing, set Wi-Fi on the serial console (`wifi_set <ssid> <pass>`),
   then open the device IP for the wiresheet.

## Rebuilding after a firmware change

GitHub does this for every build: the **package** job in `.github/workflows/ci.yml` makes the
flasher and the Windows zip. To release a version, write
`.github/release-notes/v<version>.md`, then run the **build** workflow on `control-engine` with
**Publish release** ticked. By hand:

Firmware is staged under **`fw/<version>/<chip>/`** (`chip` = `c6` | `esp32` |
`s3`), each folder holding `bootloader.bin`, `partition-table.bin` and
`ESP_Engine.bin`. From 2.0.0 there is one chip, `s3`; the `c6` and `esp32` folders are for
1.x only. Build, stage the three binaries, then regenerate the page. For **v2.1.0**:

```
idf.py set-target esp32s3 ; idf.py build   # -> fw\2.1.0\s3\
#   copy build\bootloader\bootloader.bin, build\partition_table\partition-table.bin,
#        build\ESP_Engine.bin  into fw\2.1.0\s3\
powershell -ExecutionPolicy Bypass -File .\build.ps1
```

**`build.ps1` auto-discovers every `fw/<version>/` folder** and lists
them in the dropdown, newest first — so a **future release just adds a new folder**
(e.g. `fw\2.1.0\s3\`) and reruns `build.ps1`.
No code change needed to offer a new version.

Files here:
- `flash-template.html` — the UI + flashing logic (version dropdown + chip tiles).
- `esptool.mjs` — the esptool-js bundle.
- `build.ps1` — base64-embeds the staged binaries + esptool into the template.
- `check.mjs` — checks that a generated page holds a whole ESP32-S3 image.

The generated `ESP_Engine-flasher.html` and the `fw/` binaries are **gitignored**
(build artifacts). Chip bootloader offsets: C6/S3 @0x0, WROOM @0x1000;
partition-table @0x8000, app @0x30000 (see `partitions.csv`).
