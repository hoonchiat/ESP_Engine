# Changelog

All notable changes to **ESP_Engine**. Versions follow the firmware
`ESP_ENGINE_VERSION` (surfaced in `/api/meta`, the UI header, and backups).

## [1.5.0] — 2026-12-04

The operator-dashboard release: a second browser view for running the system,
reusable logic blocks, and a round of performance and robustness work. Builds for
**ESP32-C6**, **ESP32-WROOM**, and **ESP32-S3** from one codebase.

### Added
- **Operator Dashboard** — a second view (toggle **Wiresheet | Dashboard**) with
  configurable widgets (gauge, slider, chart, toggle, editable value, dropdown,
  text label), each bound to an object slot and driven live over the same
  WebSocket. The layout is stored **on the device** (shared by every client) and
  is **responsive** (stacks full-width on phones). New `GET`/`POST /api/dashboard`;
  **Backup** now includes the dashboard alongside the wiresheet.
- **User Library** — save a selected group of objects *with their links* as a
  named, reusable block in the browser (`Ctrl+G` / ＋ Save), drag it onto any
  controller's sheet (all-or-nothing, with cross-chip and firmware-version
  checks), and **export/import** the library as JSON to share.
- **Per-priority enable gates** (`en1`/`en5`/`en16`) on every commandable object
  (`BinaryOutput`, `AnalogOutput`, `BACnetAV`, `BACnetBV`) — wire a boolean to
  release a priority level at runtime (something a value link alone can't do).
- **`AnalogOutput` on every chip** — a commandable BACnet AO on the C6/S3 (inert
  pin) and a DAC output on the WROOM, so logic restores cleanly across boards.
- Wiresheet UX — a **capacity readout** (`obj N/128 · links N/300`) with limit
  guards, an **icon toolbar**, a **collapsible/resizable** library panel, and a
  floating **mini-map**.

### Changed
- **Validation errors now name the offending object and slot**, e.g.
  `pin is not a valid digital GPIO on this chip on "BinaryOutput" (id 5, slot pin=23)`
  — far easier to fix a rejected Program, especially after restoring a backup from
  another board.
- **BACnet hardening** — device-management password support and bounds-checking on
  ReadPropertyMultiple buffers.

### Performance
- **Dual-core scan/network split** on the S3 and WROOM — the real-time scan is
  pinned to its own CPU core while Wi-Fi / web / BACnet run on the other, so a
  network burst can't stretch the scan period. No-op on the single-core C6.
- **Reduced hot-path lock holds** — the live-value stream snapshots slots under
  the lock and formats JSON outside it, so the scan and web stack run in parallel
  instead of taking turns.
- **S3 32 KB instruction cache** (from the default 16 KB) — keeps the scan's code
  resident despite cross-core cache sharing, bringing the S3's scan time in line
  with the C6's.

### Fixed
- **Live values froze on a second browser** — the `/ws` client table leaked
  abandoned sockets; it now reclaims slots on close, evicts the oldest when full,
  and multiple browsers stream concurrently.
- **Blank dashboard on load** — raised the HTTP socket headroom and load the
  dashboard assets on demand, so the startup request burst no longer drops one.
- **Dashboard writes now sync back to the wiresheet model**, so a later Program
  doesn't clobber a value changed from the dashboard.

## [1.0.0]

Initial release — the Niagara-style control engine: browser wiresheet editor,
~43 function-block object types (Niagara kitControl set), up to 128 objects /
300 links on a fixed scan, NVS persistence with auto-run on boot, a BACnet/IP
server (AI/AV/BI/BO/BV + AO, commandable with a 16-level priority array), mDNS,
a serial console, and a self-contained Web-Serial flasher. Targets: ESP32-C6,
ESP32-WROOM, ESP32-S3.
