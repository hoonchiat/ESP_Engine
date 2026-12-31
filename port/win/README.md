# ESP_Engine — Windows soft-controller (`port/win`)

A native **Windows 11 (x64)** build of ESP_Engine. It runs the *exact same* control
engine, browser wiresheet + operator dashboard, BACnet/IP server and peer
data-sharing as the ESP32 firmware, including **[AI_wiresheet](../../agent/README.md)** — compiled to a plain Windows console executable
(`ESP_Engine.exe`). No ESP32, no ESP-IDF, and no administrator rights are needed.

The device sources under `main/` and `components/` are **unchanged**. Everything
Windows-specific lives here, in a *shim layer* that maps the ESP-IDF / FreeRTOS APIs
onto Win32 / Winsock.

**Just want to run it?** Download **`ESP_Engine-win64-2.6.0.zip`** from the
[release](https://github.com/hoonchiat/ESP_Engine/releases/tag/v2.6.0), unzip it and start
`ESP_Engine.exe`. Then follow [Try AI_wiresheet](#try-ai_wiresheet). The program is not signed,
so Windows may warn you before the first start.

---

## What is real vs. simulated

| Subsystem            | On Windows |
|----------------------|------------|
| Control engine, Formula and Script VMs, link scan, NVS persistence | **Real** (`main/engine.c`, `objects.c`, `expr.c`, `script.c`), identical float results |
| Web UI (wiresheet + dashboard) | **Real** assets over a hand-written Winsock HTTP/1.1 + WebSocket server |
| AI_wiresheet panel and simulator | **Real**, the same files the ESP32-S3 serves. OpenCode as an AI service is only in this version |
| Board points (16 UI, 8 AO, 8 DO) | **Typed-in readings**, as on the ESP32-S3 until the board exists; outputs drive nothing |
| BACnet/IP server (RP/WP/RPM/COV, commandable points) | **Real** (`main/bacnet_bridge.c` + `components/bacnet`) over Winsock UDP 47808 |
| Peer data-sharing (RemoteInput/Output, dashboard peer binds) | **Real** native Winsock HTTP + RFC 6455 WebSocket clients |
| GPIO / ADC / WS2812 LED | **Simulated** in software (`src/hwsim.c`) |
| Wi-Fi radio | **Stub** — the port uses the host PC's existing network |
| mDNS peer auto-discovery | **Not ported** — add peers by IP |
| NVS flash | **File-backed** store at `%LOCALAPPDATA%\ESP_Engine\nvs.dat` |

---

## Requirements (to build it)

- **MinGW-w64 GCC** (UCRT). [Scoop](https://scoop.sh) installs it without administrator
  rights: `scoop install mingw`. If it is not on `PATH`, prepend it for the build shell (see
  below).
- **CMake ≥ 3.20** and **Ninja**, also from scoop.

No ESP-IDF, no Python, no network access at build time.

---

## Build

From the repository root, in a shell with MinGW on `PATH`:

```powershell
$env:Path = "$env:USERPROFILE\scoop\apps\mingw\current\bin;$env:Path"
cmake -S port/win -B build-win -G Ninja -DCMAKE_C_COMPILER=gcc
ninja -C build-win web_engine
```

The executable is `build-win\web_engine.exe` (rename to `ESP_Engine.exe` to ship).
Add `-DAI_WIRESHEET=OFF` to the first `cmake` line to leave the AI panel out.

GitHub also builds it for every pull request: open the run, then download
**ESP_Engine-release** under *Artifacts*. It holds the same files as a release.

To check a build, with [Node.js](https://nodejs.org) installed:

```powershell
node port/win/tools/smoke.mjs build-win/web_engine.exe
```

It uses its own empty data folder, so your saved program is not touched. TCP port 8099 and UDP port 47899 must be free.

After changing a file of the web page, run `python port/win/tools/gen_assets.py`.

### Build targets

| Target             | What it is |
|--------------------|------------|
| `web_engine`       | **The product** — engine + web UI + BACnet/IP + peer sharing. |
| `headless_engine`  | Engine only (scan loop + Formula + NVS), no server. A quick scan demo. |
| `expr_smoke`       | Toolchain check — builds the portable expression evaluator and asserts. |
| `http_smoke`       | Isolated test of the Winsock HTTP/WebSocket server shim. |
| `net_client_smoke` | Isolated test of the Winsock HTTP + WebSocket *client* shims. |

---

## Run

```powershell
.\ESP_Engine.exe            # UI at http://127.0.0.1:8080/  (loopback only)
.\ESP_Engine.exe --port 9000
.\ESP_Engine.exe --bind any # reachable from the LAN + enables peer sharing
```

A copy you built yourself is `build-win\web_engine.exe`.

### Command-line options

| Option | Meaning |
|--------|---------|
| `--port N` | HTTP / WebSocket listen port (default **8080**). |
| `--bind loopback` | Listen on **127.0.0.1 only** (default). Windows Firewall never prompts. |
| `--bind any` (or `lan`, `0.0.0.0`) | Listen on **all interfaces** — LAN browser access and cross-device peer sharing. Windows Firewall may prompt to allow inbound connections the first time. Set a device token first: `auth set <token>` in the console. |
| `--bind <ipv4>` | Listen on one specific local interface address. |
| `--help`, `-h` | Usage. |

### Console

Once running, the main thread is a small REPL (the Windows stand-in for the device's
UART console):

```
help            list commands
ver             version string
stat            object count + scan period
prog            program JSON (objects + links)
live            live slot values (one snapshot)
exec            scan execution order
peers           discovered + manual peer units
scan [ms]       show, or set, the scan period
auth            is a device token set?
auth set TOKEN  set the device token; auth clear removes it
bacpw PASSWORD  let BACnet restart or silence this unit with this password; bacpw - removes it
quit, exit      stop the soft-controller
```

If stdin is closed or redirected (launched with no console), the server keeps running
until Ctrl+C.

---

## Try AI_wiresheet

1. Start the program and open `http://127.0.0.1:8080/`.
2. Press **AI**, open **Settings**, choose the AI service and enter your key.
   [OpenCode](../../docs/v2/AI_GUIDE.md#opencode-windows-version-only) is shown only at `127.0.0.1` or `localhost`.
3. Ask for an application, such as "fan coil unit", choose metric or imperial and the options and press **Build it**.
4. Read the changes and the tests, then press **Put it live**.
5. For a script, click **+ New script** and use the **AI** tab in the editor.
6. Type terminal readings into the input blocks on the sheet and watch the outputs respond.

The [AI User Guide](../../docs/v2/AI_GUIDE.md) explains each step and has many examples.

---

## Persistence

The program, dashboard layout, manual peer list and auth token persist to
`%LOCALAPPDATA%\ESP_Engine\nvs.dat` (e.g.
`C:\Users\<you>\AppData\Local\ESP_Engine\nvs.dat`) — the Windows stand-in for the
device's NVS flash. This is a single per-Windows-user store, so it is shared by every
copy of the executable run under the same account (independent of the working
directory). It auto-runs on the next launch, exactly like the device boots its saved
program. Delete `nvs.dat` to start clean.

Edits are written by a debounced background writer ~1 s after the last change (as on
the device), so a change made and then immediately followed by `quit` may not be saved
— pause a moment before quitting.

---

## Architecture

```
port/win/
  CMakeLists.txt        build (MinGW GCC; MSVC also supported)
  shim/                 ESP-API-compatible headers (freertos/, lwip/, driver/,
                        esp_adc/, soc/, esp_http_server.h, esp_netif.h, nvs.h, …)
  src/                  Win32 / Winsock implementations:
    main_win.c          entry point, CLI parsing, console REPL
    os_win.c            FreeRTOS tasks/queues/timers/mutexes → Win32
    httpd_win.c         hand-written HTTP/1.1 + WebSocket server (esp_http_server shim)
    net_clients_win.c   esp_http_client + esp_websocket_client (peer net)
    ai_relay_win.c      sends AI requests to OpenCode (WinHTTP, fixed address)
    net_shim.c          esp_netif (host IPv4/netmask via GetAdaptersAddresses)
    nvs_win.c           file-backed NVS
    hwsim.c             simulated GPIO / ADC / WS2812
    time_win.c sys_win.c compat_win.c assets_win.c wifi_manager_win.c
  third_party/cjson/    vendored cJSON
```

**Ground rule:** nothing in `main/` or `components/` is edited for the port. All platform differences are absorbed
by `port/win/shim` + `port/win/src`, so the ESP32 firmware and the Windows controller
stay a single codebase.
