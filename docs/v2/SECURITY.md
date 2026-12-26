# Security

ESP_Engine is a LAN-connected control engine: it drives physical outputs and shares
live data with other units, and its operator drives it from a browser on the same
network. This document describes the intended trust model, what the
firmware protects against, and the roadmap for the rest.

## Trust model

- **The device API is unauthenticated by default; an optional device token gates
  changes.** Out of the box, any host that can reach the unit on port 80 can read its
  configuration and change it. You can set a **device token** — over
  the serial console or during flashing — that makes every state-changing write require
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

## Browser protection

These close the ways a **browser on another origin**
could act on the unit, without changing how operators use it:

- **CSRF protection:** every state-changing `POST` (and the `/ws` upgrade) rejects a
  request whose `Origin` is a different host than the one serving the page. The UI's own
  writes (same-origin) and unit-to-unit writes (no `Origin`) are unaffected, so a
  malicious page the operator happens to open can no longer reprogram the unit or move
  its outputs.
- **CORS narrowed:** cross-origin reads are allowed only on the three GET endpoints a
  peer's design-time picker needs (`/api/meta`, `/api/program`, `/api/slotval`); other
  endpoints no longer send `Access-Control-Allow-Origin`.
- **Response headers:** `X-Content-Type-Options: nosniff` everywhere; `X-Frame-Options:
  DENY` and a `Content-Security-Policy` (`object-src`/`base-uri`/`frame-ancestors 'none'`)
  on the page (anti-clickjacking / injection).
- **Credential hygiene:** `/api/status` no longer reads the Wi-Fi passphrase into memory;
  IP parsing on the peer endpoints is stricter.

## Access control and containment

- **Device token (bearer / cluster key):** an optional shared token, set over the serial
  console (`auth set <token>`) or during flashing, and stored in NVS. When set, every
  state-changing endpoint requires `Authorization: Bearer <token>`; reads and `/ws` stay
  open. Peer units present the same token on unit-to-unit writes, so a group shares one
  key. The API stays open until a token is set, preserving the zero-config experience.
  See the **[Device Token Guide](DEVICE_TOKEN_GUIDE.md)**.
- **SSRF containment:** `RemoteInput`/`RemoteOutput` and the peer endpoints restrict
  target IPs to the unit's own subnet, rejecting loopback, multicast, broadcast, and
  link-local addresses — so a crafted program cannot aim the unit's HTTP client at
  arbitrary hosts.
- **Write rate-limiting + persistence debounce:** a global token bucket (burst 120,
  ~60 writes/sec) caps the state-changing endpoints and returns `429 Too Many Requests`
  when exceeded. On the persistence side, NVS writes are **debounced** — a burst of edits
  (a drag, a slider sweep) collapses into a single flash commit ~1 s after the last
  change — so rapid or hostile writes cannot amplify into flash wear.

## AI_wiresheet

- **What leaves your network:** the request and the whole wiresheet, sent by the browser to
  the AI service you chose. The device itself contacts no AI service.
- **Nothing goes live by itself:** a change is checked, simulated and shown first, and is sent
  to the device only when a person presses **Put it live**. If a device token is set, the
  change needs it like any other write.
- **AI_wiresheet key:** the AI service's API key lives in the browser and is never sent to
  the device. Because the page is plain HTTP, an attacker who can alter traffic on the LAN
  could change the page and read the key, so use one with a spending limit.

## Program writes

- **A malformed program write can no longer wipe the running logic:** a
  `POST /api/program` whose body has no (or a malformed) `"objects"` array is rejected
  with `400` instead of being applied as an empty program. A truncated or corrupt write
  — a flaky client, a dropped connection — now leaves the running program intact rather
  than silently clearing it. (A valid empty program still clears, as before.) The new
  read-only `GET /api/exec` endpoint follows the same "reads stay open" posture as the
  other GET endpoints.

## Roadmap (not yet implemented)

- **Secrets at rest** — NVS encryption, optionally Flash Encryption + Secure Boot v2.
- **Transport** — optional HTTPS for the UI, or a documented "trusted VLAN only" posture.

## Reporting

This is a hobby/reference project. If you find a security issue, please open an issue
on the repository describing the impact and how to reproduce it. Do not include
credentials or data from a live deployment.
