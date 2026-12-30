# Security

ESP_Engine is a LAN-connected control engine: it drives physical outputs and shares
live data with other units, and its operator drives it from a browser on the same
network. This document describes the intended trust model, what the
firmware protects against, and the roadmap for the rest.

## Trust model

- **The device API is unauthenticated by default; an optional device token gates
  changes.** Out of the box, any host that can reach the unit on port 80 can read its
  configuration and change it. You can set a **device token** — over
  the serial console, the Windows console or during flashing — that makes every state-changing write require
  that token, while reads stay open (see the
  **[Device Token Guide](DEVICE_TOKEN_GUIDE.md)**). Whether or not a token is set, treat
  the unit as you would an unmanaged switch or PLC: **deploy it only on a trusted
  network** (an isolated controls VLAN or a segment behind a firewall), never directly
  on the public Internet or an untrusted shared LAN.
- **Traffic is plaintext HTTP/WebSocket.** Anyone able to sniff the network segment can
  read what passes to and from the unit. Use a trusted segment accordingly.
- **Peer data sharing trusts peers on the LAN.** A unit reads/writes another unit's
  points over HTTP/WebSocket with no mutual authentication; the same network-trust
  assumption applies.
- **Secrets at rest.** Wi-Fi credentials and the program are stored in NVS, which is
  not encrypted by default. A party with physical access to the flash can recover them.
  Flash encryption / Secure Boot are not enabled in the stock build.

- **The build is checked for this.** See [How it is checked](#how-it-is-checked).

## Before you connect it to a network

1. **Set a device token**: on the board `auth set <token>` over the serial console or in the
   web flasher, on Windows `auth set <token>` in its console window.
2. Put the unit on a controls network that visitors and office computers cannot reach. Never
   forward its port from the Internet. For remote access, use a VPN.
3. On Windows, leave the default `--bind loopback` unless other computers need it.
4. Block BACnet/IP (UDP 47808) between that network and others. BACnet has no login: anyone who
   can reach the port can write the commandable points, with or without a device token.

## Browser protection

These stop a **web site that you happen to open** from acting on a unit in your network:

- **Changes only from the unit's own page.** A `POST`, or the `/ws` upgrade, whose `Origin` is
  another host gets `403`. Unit-to-unit writes have no `Origin` and still work.
- **DNS rebinding.** Without a device token, a page is only served changes when the unit was
  opened by its IP address, a name without dots, or a `.local`, `.lan`, `.home`, `.internal` or
  `.home.arpa` name. To use another DNS name, set a token.
- **Reads by other pages** are limited to `/api/meta`, `/api/program` and `/api/slotval`, and to
  pages that were themselves opened from a local address. That is what a peer's point picker needs.
- **Content-Security-Policy.** The page runs only its own scripts: none inside a value, a name or
  a program, and none from another site. It cannot be shown inside another page.

## Access control and containment

- **Device token (bearer / cluster key):** when set, every change needs
  `Authorization: Bearer <token>`; reads and `/ws` stay open. Peer units present the same token,
  so a group shares one key. See the **[Device Token Guide](DEVICE_TOKEN_GUIDE.md)**.
- **Guessing the token:** after 10 wrong tokens an address gets `429` for 30 seconds.
- **BACnet restart and silence need a password.** `ReinitializeDevice` and
  `DeviceCommunicationControl` are refused until you set one: with `config` on the board's serial
  console, or `bacpw <password>` on Windows. After a wrong password the next try must wait 2 seconds.
- **Where a unit connects to:** `RemoteInput`, `RemoteOutput` and the peer endpoints reach only
  the unit's own subnet, and follow no redirects.
- **Write limit:** a burst of 120 changes and about 60 a second, then `429`. Saves to flash are
  collected, so many edits do not wear it out.

## Broken and hostile input

- **Size and time limits:** each endpoint has a largest body (`413` above it), and a body must
  arrive within 10 seconds.
- **JSON** may be nested 16 levels deep.
- **A malformed program cannot wipe the running logic.** Without a valid `"objects"` array a
  `POST /api/program` gets `400`, and the running program stays.
- **Scripts** run in a sandbox with a step limit. They reach only their own slots and variables.
- **Values from peers** that are not finite numbers are ignored.

## AI_wiresheet

- **What leaves your network:** the request and the whole wiresheet, or from the script editor the open script and the
  names of what it is wired to, sent by the browser to the AI service you chose. A board contacts no AI service.
  OpenRouter and OpenCode pass the request on to the company that runs the model.
- **Nothing goes live by itself:** a change is checked, simulated and shown first, and is sent
  to the device only when a person presses **Put it live**, or **Save** for the text of a script. If a device token is set, the
  change needs it like any other write.
- **OpenCode, in the Windows version only:** `ESP_Engine.exe` sends these requests, because OpenCode refuses those of a
  web page. It reaches only OpenCode's address, over HTTPS, and only for a browser on the same PC.
- **AI_wiresheet key:** the AI service's API key lives in the browser and is never sent to
  a board. With OpenCode it passes through `ESP_Engine.exe` on your PC, which does not save it. Because the page is plain HTTP, an attacker who can alter traffic on the LAN
  could change the page and read the key, so use one with a spending limit.

## How it is checked

- **CodeQL** analyses the C code as built for the board and for Windows, the page, the tools and
  the GitHub workflows, on every push and weekly: `.github/workflows/codeql.yml`. The repository
  teaches it which ESP-IDF functions deliver data from the network.
- **Semgrep Community Edition** runs its public security rules on every push: `tests/semgrep.sh`, which
  also says which rules are left out and why.
- **Fuzzing** feeds damaged input to the BACnet decoder, the program and edit API and the script
  compiler, with memory and arithmetic checks on: `tests/fuzz.sh`, one minute in every build.
- **Attack tests** run against the Windows program, which has the same web code as the board: other
  origins, DNS rebinding, deep JSON, oversized and trickled requests, and wrong tokens.
- **GitHub actions** are pinned to exact commits and cannot write to the repository; only the job
  that publishes a release can.

These checks do not run on a physical ESP32-S3, and nobody outside the project has audited it.

## Known limits

- Reads are open to everyone who can reach the unit, also when a token is set.
- One slow sender can delay the web page of a board for a while. The control scan runs on the
  other core and goes on.
- On Windows the token is in `%LOCALAPPDATA%\ESP_Engine\nvs.dat` as plain text, readable by
  programs of the same user.

## Roadmap (not yet implemented)

- **Secrets at rest** — NVS encryption, optionally Flash Encryption + Secure Boot v2.
- **Transport** — optional HTTPS for the UI, or a documented "trusted VLAN only" posture.

## Reporting

If the repository's **Security** tab offers **Report a vulnerability**, please use it: the report
stays private until there is a fix. Otherwise open an issue that says only that you found a
security problem and in which version, without the details. Never include credentials or data
from a live site.
