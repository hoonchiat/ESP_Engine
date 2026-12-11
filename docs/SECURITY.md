# Security

ESP_Engine is a LAN-connected control engine: it drives physical outputs and shares
live data with other units, and its operator drives it from a browser on the same
network. This document describes the intended trust model, what v1.6.1 hardened, and
the roadmap for the rest.

## Trust model

- **The device API is not authenticated.** Any host that can reach the unit on port 80
  can read its configuration and change it. Treat the unit as you would an unmanaged
  switch or PLC: **deploy it only on a trusted network** (an isolated controls VLAN or
  a segment behind a firewall), never directly on the public Internet or an untrusted
  shared LAN. Device-level authentication is on the roadmap (see below).
- **Traffic is plaintext HTTP/WebSocket.** Anyone able to sniff the network segment can
  read what passes to and from the unit. Use a trusted segment accordingly.
- **Peer data sharing trusts peers on the LAN.** A unit reads/writes another unit's
  points over HTTP/WebSocket with no mutual authentication; the same network-trust
  assumption applies.
- **Secrets at rest.** Wi-Fi credentials and the program are stored in NVS, which is
  not encrypted by default. A party with physical access to the flash can recover them.
  Flash encryption / Secure Boot are not enabled in the stock build.

## What v1.6.1 hardened

v1.6.1 is a defence-in-depth pass that closes the ways a **browser on another origin**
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

## Roadmap (not yet implemented)

- **Device authentication** — a device token/password set over the serial console and
  required on state-changing endpoints; peers present a shared cluster key. This is the
  item that would let the unit live on a less-trusted network.
- **SSRF containment** — restrict peer/RemoteOutput target IPs to the local subnet.
- **Write rate-limiting / NVS-write debounce** — curb flash wear and abuse.
- **Secrets at rest** — NVS encryption, optionally Flash Encryption + Secure Boot v2.
- **Transport** — optional HTTPS for the UI.

## Reporting

This is a hobby/reference project. If you find a security issue, please open an issue
on the repository describing the impact and how to reproduce it. Do not include
credentials or data from a live deployment.
