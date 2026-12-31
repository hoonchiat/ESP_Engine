# Changelog

All notable changes to **ESP_Engine**. Versions follow the firmware
`ESP_ENGINE_VERSION` (surfaced in `/api/meta`, the UI header, and backups).

This file covers 2.x. For 1.0.0 to 1.8.3, see [the 1.x changelog](docs/v1/CHANGELOG.md).

## [2.6.0] — 2026-12-31

### Added
- **Supervisor** object: reads the mode (occupied, unoccupied, warm-up, cool-down) that the BMS writes, raises an alarm and
  uses a mode of your choice when the BMS stops writing, and handles an after-hours button. See the
  [Supervisor Guide](docs/v2/SUPERVISOR_GUIDE.md).
- **Ventilation** object: the outdoor airflow of a zone after the method of ASHRAE 62.1, and the damper position for it, fixed,
  by CO2 or with an airflow sensor. The page warns until the engineer's airflow and the measured damper position are
  entered. See the [Ventilation Guide](docs/v2/VENTILATION_GUIDE.md).
- **Variable air volume** after ideas of ASHRAE Guideline 36: the AI has recipes for a VAV box, a single-zone air handler with a
  variable-speed fan, and an air handler for several VAV boxes. New objects **ZoneRequests**, **RequestTotal** and
  **TrimRespond**. The AI can use the remote inputs, and the simulation can lose a remote controller. See the
  [VAV Guide](docs/v2/VAV_GUIDE.md) for what an engineer must check.
- **Fault detection for air handlers:** the **AirFaults** object finds leaking or stuck valves, a stuck damper, heating and cooling
  together, and wrong sensors. The AI's air handlers include it, with an alarm and the fault number on AV7. See the
  [Fault Guide](docs/v2/FAULT_GUIDE.md).
- **ASHRAE** button: lists which control items the program has, which are missing, and which the engineer decides. It needs no AI
  service, and it does not certify anything.
- BACnet: eight Multi-state Value objects (MSV-0 to MSV-7) with the names of the modes in State_Text.

### Changed
- **AI applications use the Supervisor object for the schedule.** The BMS must write the mode again at least every 5
  minutes. Outdoor air stays closed during warm-up. Rooftop and AHU applications use the Ventilation object for the
  minimum outdoor air. Existing programs do not change.

### Fixed
- **AI: compressor stopped before its minimum on time.** In some simple units with a fan that runs only on a call, the fan
  stopped with the cooling call, and that stopped the compressor at once. The AI is now told to keep the fan on. **Check
  programs that the AI made before this version:** the fan command must also be on while the compressor runs.
- **AI: corrections that could not finish.** When the AI first removed an object and then wanted to keep it after all, every further
  correction failed.
- **AI: BACnet reset on the wrong number.** When a request named BV1 for the reset, the AI sometimes used BV0. **Check the
  BACnet numbers of programs that the AI made before this version.**

## [2.5.0] — 2026-12-31

### Added
- **Metric or imperial:** the page asks for every new AI application, before the AI starts. The recipes, setpoints, tests
  and BACnet units follow the choice. See the [AI User Guide](docs/v2/AI_GUIDE.md#units).
- **Psychrometric** object: dew point, wet bulb, enthalpy, humidity ratio and density from temperature and relative
  humidity, metric or imperial, with the altitude of the site. See the
  [Object Guide](docs/v2/OBJECT_GUIDE.md#psychrometric--moist-air).
- BACnet unit kJ/kg dry air (149) in the `units` list.
- [ASHRAE plan](docs/v2/ASHRAE_PLAN.md): what the recipes follow today and what is missing.

### Changed
- **A temperature sensor (`UniversalInput`) with `units` °F now reads °F.** Before, °F was only a label and the value stayed
  in °C. If your program converts it itself, remove that conversion.
- **AI applications take occupancy from the schedule of the BMS** through a BACnet value, unless you ask for a contact. They
  include the `BACnetServer` object, and the page warns when it is missing.
- AI applications keep heating and cooling 3 K (5 °F) apart. The deadband, the minimum outdoor air and the economizer limit
  are BACnet values that an engineer can change.

### Fixed
- Applications built by the AI could not be reached by a BMS, because the `BACnetServer` object was missing.
- Percentage setpoints in AI applications were labelled °C on BACnet.

## [2.4.1] — 2026-12-31

### Added
- The web page has its own icon in the browser tab and in bookmarks.
- User Guide: what to do when a VPN or proxy in the browser keeps it from a unit, with an error such as
  `400 Bad Request` and `nghttpx`.

## [2.4.0] — 2026-12-31

### Added
- The AI panel shows how many tokens a request has used so far.

### Changed
- **The AI uses fewer tokens.** The planning step gets short instructions, and a change you ask for before
  **Put it live** or **Use this text** is answered with only what changes. See
  [Use fewer tokens](docs/v2/AI_GUIDE.md#use-fewer-tokens).
- Gemini Flash-Lite now thinks a little before it answers, and makes fewer mistakes.
- Claude keys: instructions that are sent again within 5 minutes cost less.

## [2.3.0] — 2026-12-30

### Added
- **OpenRouter** as an AI service, with an API key, for the wiresheet and for scripts. See the
  [AI User Guide](docs/v2/AI_GUIDE.md#openrouter).

### Changed
- When the AI repairs a mistake it sends only the corrections, not the whole application again. The
  corrected draft goes through all checks and tests as before.

### Fixed
- Very large numbers, such as a script setting of `3e28`, were converted in a way that C does not define.
  Fuzzing found it; no wrong value was seen.

## [2.2.0] — 2026-12-30

### Added
- **DeepSeek** as an AI service, with an API key, for the wiresheet and for scripts. See the
  [AI User Guide](docs/v2/AI_GUIDE.md#deepseek).
- **OpenCode** as an AI service, with an API key, in the Windows version. The program sends the
  requests, because OpenCode does not answer a web page. Only a browser on the same PC can use it.

### Changed
- While the AI works, a clock shows for how long already, and what it is doing.
- An AI answer that is blank, cut off or broken off is now reported as such.

## [2.1.0] — 2026-12-29

### Added
- **Script objects.** Write your own object in a small C-like language: declare `input`,
  `output` and saved `config` slots, then `start()` and `loop()`, and `change()` with
  `changed()` to react once when an input changes and tell which one. With PID, dew point, enthalpy, run hours
  and eight more HVAC functions, timers, arrays, functions
  and `retain` variables that survive a power cut. A script that makes a mistake
  is stopped; it cannot stall the scan. See the [Script Guide](docs/v2/SCRIPT_GUIDE.md),
  25 [examples](docs/v2/SCRIPT_EXAMPLES.md), all [functions](docs/v2/SCRIPT_FUNCTIONS.md) and the [language reference](docs/v2/SCRIPT_LANGUAGE.md).
- **Script editor in the wiresheet**: colours, suggestions, mistakes marked while you type,
  live values beside the text, a `print()` log, and a test in the browser before you save: one loop for each
  click, or running by itself every 0.5 to 10 seconds while you change the inputs.
- **One script, many objects**, each with its own wires and settings. A backup holds all
  scripts; a My Library group carries the scripts that its objects use.
- **An AI for scripts**, in the script editor. It writes or changes only the text of the open script, which is
  compiled and tested before you see it, and runs when you press Save. The AI of the wiresheet
  works with objects only; it can place and wire a script object.
- API: `GET /api/scripts`, `GET` and `POST /api/script`.
- [AI User Guide](docs/v2/AI_GUIDE.md): setup, a first application step by step, and examples.
- **Web flasher: Update and keep.** It reads which version a board has and can update 2.x without
  erasing the program, settings, Wi-Fi and token. What it writes is read back and compared.

### Changed
- The web flasher is for 2.x on the ESP32-S3 only, and refuses other chips. For the ESP32-C6 and
  ESP32-WROOM, use the one of release 1.8.3.
- The firmware image carries its version number.
- GitHub flashes a simulated ESP32-S3 with the web flasher before it is offered for a release.
- GitHub runs the script, engine and AI tests for every change.

### Security
A review of the whole code, with [the results and limits](docs/v2/SECURITY.md).
- **A small damaged request could restart a board.** Earlier versions have this fault,
  so update boards that others can reach.
- **BACnet restart and silence need a password.** `ReinitializeDevice` and `DeviceCommunicationControl`
  are refused until one is set, with `config` on the serial console or `bacpw` on Windows.
- **Without a device token, open the unit by its IP address or local name.** This stops a web site
  from reaching it through a DNS trick. With a token, any name works.
- Ten wrong device tokens in a row block an address for 30 seconds. Slow and oversized requests are cut off.
- The page runs only its own scripts, and only local pages can read the program from another address.
- The Windows console can set the device token (`auth set`) and warns when it is missing on a LAN.
- The BACnet task has more stack; long replies came close to its end.
- On Windows, the connection to a peer unit uses secure random numbers and checks one more length.
- CodeQL, Semgrep and fuzzing run on GitHub for every change, and the workflows use pinned actions.

### Fixed
- Replacing a scripted object in a running program lost a little memory each time.
- On Windows, a crash while saving could leave a damaged settings file.
- The web flasher said that the board was restarting, but did not restart it.

## [2.0.0] — 2026-12-26

### Added
- **AI_wiresheet.** Describe an application or a change in the wiresheet page; the AI's
  answer is checked and simulated in the browser, and goes live when you approve it. For a vague request it
  first gives the I/O list and the choices to make. In the ESP32-S3
  firmware and the Windows program; `-DAI_WIRESHEET=OFF` leaves it out. See `agent/README.md`.
  When a Gemini model is busy or at its limit, another one answers.
- **Live program update**: `POST /api/program?keep=1[&rev=N]` changes the running program
  without a restart. Unchanged objects keep their timers, PID state and outputs; an output
  that nothing drives any more is switched off. `/api/program` now carries `rev`; a stale
  `rev` gets 409.
- **Light and dark style** for the whole page, and a **text size** choice from 85% to 150%.
  Each browser remembers its own.
- **Links go around objects** on the wiresheet (`main/route.js`).
- **Board points** `UniversalInput`, `UniversalContact`, `BoardAnalogOutput` and
  `BoardBinaryOutput` (16 UI, 8 AO, 8 DO) in AI_wiresheet builds, with typed-in readings
  until the board exists, and BACnet AI 0-15, BI 0-15 and AO 0-7 to match.

### Removed
- **ESP32-C6 and ESP32-WROOM support.** 2.0.0 runs on the ESP32-S3 only, and a build for
  another chip stops with a message. The last release for those boards is
  [v1.8.3](https://github.com/hoonchiat/ESP_Engine/releases/tag/v1.8.3). Their backups can be restored on an S3; pins it does not have are listed.
- The DAC pin of `AnalogOutput`, which only the ESP32-WROOM had. The object stays, as a
  commandable BACnet AO.

### Changed
- GitHub builds the Windows program too, runs it through a short test, and makes the
  release downloads. The Windows program is one file without extra DLLs, and is not signed.
- **Separate documentation for 2.x and 1.x**: `docs/v2/` and `docs/v1/`.
- The web page is stored and sent gzipped, which frees more than 100 KB of flash.

### Fixed
- Windows program: a save or an AI change could fail with "receive failed" when the browser
  sent the program a moment after the request headers.
