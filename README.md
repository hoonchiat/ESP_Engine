# ESP_Engine

An ESP32-C6 Niagara-style control engine with a browser wiresheet (in
progress). The base firmware connects to Wi-Fi and serves a web page; Wi-Fi
credentials are entered over the serial console and stored in NVS, so they
survive reboots and power cycles.

## Features

- **Wi-Fi station** — connects to your router/AP.
- **Console-configured credentials** — set SSID/password over the serial REPL.
- **Persistent** — credentials are saved in an NVS namespace (`wifi_cfg`) and
  auto-connect on every boot.
- **Web server** — a status dashboard at `http://<device-ip>/` plus a JSON
  endpoint at `/api/status`.

## Build & flash

ESP-IDF v5.4.x, target `esp32c6`. From the project directory:

```powershell
. C:\esp\v5.4.4\esp-idf\export.ps1
idf.py set-target esp32c6
idf.py build
idf.py -p COM7 flash monitor
```

## Console commands

The REPL runs on UART0 (the CH340K USB-UART bridge, e.g. COM7), prompt
`engine>`:

| Command | Description |
| --- | --- |
| `wifi_set <ssid> [password]` | Store credentials in NVS (omit password for an open network) |
| `wifi_connect` | Connect now using stored credentials |
| `wifi_disconnect` | Disconnect |
| `wifi_status` | Show stored SSID and live link status / IP |
| `wifi_erase` | Forget stored credentials |
| `help` | List all commands |

### Example

```
engine> wifi_set MyHomeWiFi s3cret-pass
Saved SSID 'MyHomeWiFi' (with password).
Run 'wifi_connect' to apply now (auto-connects on next boot).
engine> wifi_connect
Connecting... (ESP_OK)
engine> wifi_status
Stored SSID : MyHomeWiFi
Security    : password set
Connected   : yes
IP address  : 192.168.1.42
```

Then open `http://192.168.1.42/` in a browser on the same network.

## Source layout

| File | Responsibility |
| --- | --- |
| `main/embedded_engine_main.c` | Startup: NVS, Wi-Fi, web server, console |
| `main/wifi_manager.c/.h` | Wi-Fi STA + NVS credential storage |
| `main/web_server.c/.h` | HTTP server (`/`, `/api/status`) |
| `main/console_cmds.c/.h` | `wifi_*` REPL commands |
| `main/index.html` | Status page (embedded into flash) |

## Notes

- Flash config defaults to 4 MB with the "single app, large" partition table
  to fit the Wi-Fi + HTTP + console image. Adjust in `sdkconfig.defaults` if
  your board differs.
- Credentials are stored in plaintext in NVS. Enable NVS encryption if the
  threat model requires it.
