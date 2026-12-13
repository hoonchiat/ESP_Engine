# ESP_Engine — Windows code signing (self-signed, for your own machines)

This signs the native Windows soft-controller (`web_engine.exe`) with a
**self-signed** Authenticode certificate so it runs without the Windows
*"Open File – Security Warning / unknown publisher"* prompt **on machines you
control** (any PC where you import the certificate).

## What this does and does NOT do

| Prompt | Fixed by this? |
| --- | --- |
| "Open File – Security Warning" / *Unknown Publisher* (yellow) on a signed exe | **Yes**, on any PC where `install-trust.ps1` has been run |
| UAC *Unknown Publisher* elevation dialog | Yes (not relevant — `web_engine` needs no elevation) |
| Microsoft **SmartScreen** *"Windows protected your PC"* (blue) on a downloaded file | **No** — SmartScreen uses Microsoft's cloud reputation, which a self-signed cert does not have |

A self-signed certificate is trusted **only where you install it**. It gives you
no SmartScreen reputation. If a copy still carries *Mark-of-the-Web* (it was
downloaded from the internet / extracted from a downloaded ZIP), SmartScreen can
still show the blue prompt even on a machine that trusts the cert. Two ways to
avoid that:

- Deliver the exe **without** Mark-of-the-Web — e.g. via USB (FAT32/exFAT) or a
  desktop-sync client — so no internet-zone flag is ever applied; or
- clear it on the target copy: `Unblock-File .\web_engine.exe`.

For a build that runs clean for **anyone who downloads it**, you need a
CA-issued (ideally EV) code-signing certificate instead — then sign with the
same `sign-exe.ps1` pointed at that cert.

## Files

- `ESP_Engine-CodeSign.cer` — the **public** certificate. Safe to share/commit.
  Import it on each machine to trust signed builds.
- `install-trust.ps1` — run **once per machine, as Administrator**. Imports the
  `.cer` into LocalMachine Trusted Root + Trusted Publishers.
- `sign-exe.ps1` — sign a (new) build. Run on the machine holding the private key.
- The **private key** lives in that machine's `CurrentUser\My` store. It is never
  written to this folder. Do **not** commit a `.pfx`.

## Workflow

1. **Sign the build** (on the machine that created the cert):
   ```powershell
   powershell -ExecutionPolicy Bypass -File .\sign-exe.ps1 -Exe ..\..\..\path\to\web_engine.exe
   ```
2. **Trust it on each of your machines** (elevated PowerShell, once per PC):
   ```powershell
   powershell -ExecutionPolicy Bypass -File .\install-trust.ps1
   ```
3. Ship the **signed** `web_engine.exe`. On any trusted PC it runs without the
   unknown-publisher prompt. (Hand it over by USB/sync, or `Unblock-File` it, to
   also avoid the SmartScreen download prompt.)

## Re-creating the certificate (only if lost)

```powershell
New-SelfSignedCertificate -Type CodeSigningCert -Subject "CN=ESP_Engine Soft-Controller" `
  -CertStoreLocation Cert:\CurrentUser\My -KeyUsage DigitalSignature -KeyExportPolicy Exportable `
  -KeyAlgorithm RSA -KeyLength 3072 -HashAlgorithm SHA256 -NotAfter (Get-Date).AddYears(5)
```
Then re-export the public `.cer` and re-run `install-trust.ps1` on every machine
(a new cert has a new identity, so old signatures/trust don't carry over).

## Back up the private key (optional, to sign on another machine)

`certmgr.msc` → Personal → Certificates → *ESP_Engine Soft-Controller* → right-click
→ All Tasks → Export → **Yes, export the private key** → PFX, set a password.
Store the `.pfx` somewhere safe (not this repo); import into `CurrentUser\My` on
the other machine to sign there.
