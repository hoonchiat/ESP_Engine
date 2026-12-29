# ESP_Engine Web Flasher

A single self-contained HTML page that puts **ESP_Engine 2.x** on an **ESP32-S3** over USB, from
the browser. The firmware and the flashing engine
([esptool-js](https://github.com/espressif/esptool-js)) are embedded, so it works fully offline.
For the ESP32-C6 and ESP32-WROOM, use the flasher of
[release v1.8.3](https://github.com/hoonchiat/ESP_Engine/releases/tag/v1.8.3).

## Using it

1. Download **`ESP_Engine-flasher.html`** from the
   [release](https://github.com/hoonchiat/ESP_Engine/releases/tag/v2.1.0) and open it in **desktop Chrome or Edge** (Web Serial
   is Chromium-only).
   - If the browser blocks serial from a local file, serve it:
     `python -m http.server 8777` then open `http://localhost:8777/ESP_Engine-flasher.html`.
2. **Provisioning** (optional) — Wi-Fi and one shared token for new and erased boards.
3. **Connect** — plug in the board, click connect, pick its serial port. The page checks that it
   is an ESP32-S3 and reads which ESP_Engine it has.
4. **Flash** — then the board restarts.
   - **Update and keep** writes only the bootloader, the partition table and the app. The program,
     settings, Wi-Fi and token stay. It is offered for a board with the same or an older 2.x and the same
     partition table.
   - **Erase everything** erases the chip first. Take a **Backup** from the unit's web page before that.
     Without provisioning, set Wi-Fi on the serial console afterwards (`wifi_set <ssid> <pass>`).

Everything written is read back by checksum. If the page says it failed, the board does not hold a whole
firmware: connect again and repeat.

## Rebuilding after a firmware change

GitHub does this for every build: the **package** job in `.github/workflows/ci.yml` makes the
flasher and the Windows zip. To release a version, write
`.github/release-notes/v<version>.md`, then run the **build** workflow on `control-engine` with
**Publish release** ticked. By hand:

Firmware is staged under **`fw/<version>/s3/`**, each folder holding `bootloader.bin`,
`partition-table.bin` and `ESP_Engine.bin`. Folders of 1.x are left out. Build, stage the three
binaries, then regenerate the page. For **v2.1.0**:

```
idf.py set-target esp32s3 ; idf.py build   # -> fw\2.1.0\s3\
#   copy build\bootloader\bootloader.bin, build\partition_table\partition-table.bin,
#        build\ESP_Engine.bin  into fw\2.1.0\s3\
powershell -ExecutionPolicy Bypass -File .\build.ps1
```

**`build.ps1` finds every `fw/<version>/` folder** and lists them newest first, so a page can offer
several versions. The page reads the version of a board from its app image, where `CMakeLists.txt` puts
`ESP_ENGINE_VERSION`. The 2.0.0 release holds a commit there instead, which the page knows (`NAMED` in
`flash-template.html`).

Files here:
- `flash-template.html` — the UI + flashing logic (version, provisioning, update or erase).
- `esptool.mjs` — the esptool-js bundle.
- `build.ps1` — base64-embeds the staged binaries + esptool into the template.
- `check.mjs` — checks that a generated page holds a whole ESP32-S3 image.
- `test-page.mjs` — opens a generated page in Chromium and flashes a simulated ESP32-S3 that speaks the
  loader's serial protocol: update and keep, erase and provision, and the boards that must be refused.

The generated `ESP_Engine-flasher.html` and the `fw/` binaries are **gitignored**
(build artifacts). Bootloader @0x0, partition table @0x8000, app @0x30000 (see `partitions.csv`).
