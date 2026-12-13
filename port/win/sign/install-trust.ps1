# install-trust.ps1 — run ONCE per machine, as Administrator.
#
# Imports the ESP_Engine self-signed code-signing certificate (public part) into
# the LocalMachine "Trusted Root Certification Authorities" and "Trusted
# Publishers" stores, so that ESP_Engine executables signed with it run WITHOUT
# the "Open File - Security Warning / unknown publisher" prompt on this PC.
#
# This does NOT give the file Microsoft SmartScreen cloud reputation: a copy that
# still carries Mark-of-the-Web (i.e. was downloaded from the internet) can still
# show the blue "Windows protected your PC" SmartScreen prompt. See README.md.
#
# Usage (elevated PowerShell):
#   powershell -ExecutionPolicy Bypass -File .\install-trust.ps1
#   # or point at a specific .cer:
#   powershell -ExecutionPolicy Bypass -File .\install-trust.ps1 -Cer C:\path\ESP_Engine-CodeSign.cer

#Requires -RunAsAdministrator
param([string]$Cer = (Join-Path $PSScriptRoot "ESP_Engine-CodeSign.cer"))
$ErrorActionPreference = "Stop"

if (-not (Test-Path $Cer)) { throw "Certificate not found: $Cer" }

Import-Certificate -FilePath $Cer -CertStoreLocation Cert:\LocalMachine\Root            | Out-Null
Import-Certificate -FilePath $Cer -CertStoreLocation Cert:\LocalMachine\TrustedPublisher | Out-Null

$c = Get-PfxCertificate -FilePath $Cer
Write-Host "Imported into LocalMachine Trusted Root + Trusted Publishers:"
Write-Host ("  subject    : {0}" -f $c.Subject)
Write-Host ("  thumbprint : {0}" -f $c.Thumbprint)
Write-Host ""
Write-Host "Signed ESP_Engine executables now run without the unknown-publisher prompt on this PC."
