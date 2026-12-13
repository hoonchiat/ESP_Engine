# sign-exe.ps1 — sign an ESP_Engine executable with the self-signed code-signing
# certificate. Run on the machine that HOLDS THE PRIVATE KEY (the one that created
# the cert — it lives in CurrentUser\My there). No admin needed.
#
# Usage:
#   powershell -ExecutionPolicy Bypass -File .\sign-exe.ps1 -Exe ..\..\path\web_engine.exe
#
# To sign on a different machine you must first move the private key there: export
# a .pfx from the creating machine (certmgr.msc -> Personal -> the cert -> Export,
# "Yes, export the private key", set a password) and import it into that machine's
# CurrentUser\My. NEVER commit a .pfx — it contains the private key.

param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [string]$TimeStampServer = "http://timestamp.digicert.com"
)
$ErrorActionPreference = "Stop"
if (-not (Test-Path $Exe)) { throw "Not found: $Exe" }

$subject = "CN=ESP_Engine Soft-Controller"
$cert = Get-ChildItem Cert:\CurrentUser\My | Where-Object {
    $_.Subject -eq $subject -and ($_.EnhancedKeyUsageList.ObjectId -contains "1.3.6.1.5.5.7.3.3")
} | Sort-Object NotAfter -Descending | Select-Object -First 1
if (-not $cert) {
    throw "Signing cert '$subject' not found in CurrentUser\My on this machine. See README.md to create or import it."
}

try {
    $sig = Set-AuthenticodeSignature -FilePath $Exe -Certificate $cert -HashAlgorithm SHA256 `
        -TimeStampServer $TimeStampServer -ErrorAction Stop
    $ts = "yes ($TimeStampServer)"
} catch {
    Write-Warning "Timestamp server unreachable; signing without a timestamp (valid until cert expiry)."
    $sig = Set-AuthenticodeSignature -FilePath $Exe -Certificate $cert -HashAlgorithm SHA256
    $ts = "no"
}

Write-Host ("Signed      : {0}" -f $Exe)
Write-Host ("  status    : {0}" -f $sig.Status)
Write-Host ("  signer    : {0}" -f $sig.SignerCertificate.Subject)
Write-Host ("  timestamp : {0}" -f $ts)
Write-Host ""
Write-Host "Note: status 'UnknownError (root not trusted)' is normal until this machine has run"
Write-Host "install-trust.ps1 (as admin). After that it reads 'Valid'."
