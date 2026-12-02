# ESP_Engine Web Flasher

A single self-contained HTML page that flashes **ESP_Engine** onto an
**ESP32-C6** or **ESP32-WROOM** over USB, from the browser. It **reads the
connected chip and flashes the matching build**; the firmware and the flashing
engine ([esptool-js](https://github.com/espressif/esptool-js)) are embedded, so
it works fully offline.

## Using it

1. Open **`ESP_Engine-flasher.html`** in **desktop Chrome or Edge** (Web Serial
   is Chromium-only).
   - If the browser blocks serial from a local file, serve it:
     `python -m http.server 8777` then open `http://localhost:8777/ESP_Engine-flasher.html`.
2. **Choose firmware** — ESP32-C6 or ESP32-WROOM.
3. **Connect** — the tool reads the chip and confirms it matches (it warns, but
   still lets you flash a mismatch).
4. **Erase & Flash** — full-chip erase then write; the board reboots.
   After flashing, set Wi-Fi on the serial console (`wifi_set <ssid> <pass>`),
   then open the device IP for the wiresheet.

## Rebuilding after a firmware change

Build each target and stage its three binaries, then regenerate the page:

```
idf.py set-target esp32c6 ; idf.py build
#   copy build\bootloader\bootloader.bin, build\partition_table\partition-table.bin,
#        build\ESP_Engine.bin   ->  tools\flasher\fw\c6\
idf.py set-target esp32    ; idf.py build      # same three -> tools\flasher\fw\esp32\
powershell -ExecutionPolicy Bypass -File .\build.ps1
```

Files here:
- `flash-template.html` — the UI + flashing logic (reused from the Matter flasher).
- `esptool.mjs` — the esptool-js bundle.
- `build.ps1` — base64-embeds the staged binaries + esptool into the template.

The generated `ESP_Engine-flasher.html` and the `fw/` binaries are **gitignored**
(build artifacts). Chip bootloader offsets: C6 @0x0, WROOM @0x1000;
partition-table @0x8000, app @0x30000 (see `partitions.csv`).
