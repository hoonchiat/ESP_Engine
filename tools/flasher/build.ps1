# Rebuilds ESP_Engine-flasher.html from flash-template.html + esptool.mjs + the
# staged firmware in fw\c6, fw\esp32 and fw\s3. The page reads the connected chip
# and flashes the matching build (Web Serial, offline, self-contained).
#
# Stage firmware after building each target (from the project root), e.g.:
#   idf.py set-target esp32c6 ; idf.py build
#     copy build\bootloader\bootloader.bin, build\partition_table\partition-table.bin,
#          build\ESP_Engine.bin   ->  tools\flasher\fw\c6\
#   idf.py set-target esp32    ; idf.py build   (same three -> tools\flasher\fw\esp32\)
#   idf.py set-target esp32s3  ; idf.py build   (same three -> tools\flasher\fw\s3\)
# Then:  powershell -ExecutionPolicy Bypass -File .\build.ps1
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$out  = Join-Path $here 'ESP_Engine-flasher.html'

# esptool-js: rewrite `export{A as B,...}` into a globalThis assignment so the
# bundle runs as a classic <script> from file:// (no CORS / no module loader).
$esptool = [IO.File]::ReadAllText((Join-Path $here 'esptool.mjs'))
$esptool = [regex]::Replace($esptool, 'export\{([^}]*)\}', {
  param($m)
  $pairs = $m.Groups[1].Value -split ',' | ForEach-Object {
    $kv = $_ -split ' as '; "$($kv[1].Trim()):$($kv[0].Trim())"
  }
  'globalThis.esptool={' + ($pairs -join ',') + '}'
})

function B64($p){ [Convert]::ToBase64String([IO.File]::ReadAllBytes($p)) }

# One firmware entry. $blOffset = 0 (C6/C3/S3: bootloader @0x0) or 4096 (ESP32: @0x1000).
# partition-table @0x8000 (32768), factory app @0x30000 (196608) per partitions.csv.
function FwEntry($key, $chip, $label, $desc, $dir, $blOffset) {
  $bl = Join-Path $dir 'bootloader.bin'
  $pt = Join-Path $dir 'partition-table.bin'
  $ap = Join-Path $dir 'ESP_Engine.bin'
  if (-not (Test-Path $ap)) { Write-Output "  (skip $key - no ESP_Engine.bin in $dir)"; return $null }
  $parts = "[{addr:$blOffset,b64:`"$(B64 $bl)`"},{addr:32768,b64:`"$(B64 $pt)`"},{addr:196608,b64:`"$(B64 $ap)`"}]"
  return "$key`:{chip:`"$chip`",label:`"$label`",desc:`"$desc`",parts:$parts}"
}

$entries = @()
$entries += FwEntry 'c6'    'ESP32-C6' 'ESP_Engine - ESP32-C6'    'Control engine + wiresheet + BACnet/IP' (Join-Path $here 'fw\c6')    0
$entries += FwEntry 'esp32' 'ESP32'    'ESP_Engine - ESP32-WROOM' 'Control engine + wiresheet + BACnet/IP + DAC AnalogOutput' (Join-Path $here 'fw\esp32') 4096
$entries += FwEntry 's3'    'ESP32-S3' 'ESP_Engine - ESP32-S3'    'Control engine + wiresheet + BACnet/IP (onboard WS2812 on GPIO48)' (Join-Path $here 'fw\s3') 0
$entries = @($entries | Where-Object { $_ })
if ($entries.Count -eq 0) { throw 'No firmware staged. Build a target and copy its bins into fw\<chip>\ first.' }
$fw = 'window.FW={' + ($entries -join ',') + '};'

$tpl = [IO.File]::ReadAllText((Join-Path $here 'flash-template.html'))
$tpl = $tpl.Replace('/*__ESPTOOL__*/', $esptool).Replace('/*__FW__*/', $fw)
[IO.File]::WriteAllText($out, $tpl, (New-Object System.Text.UTF8Encoding($false)))
$fi = Get-Item $out
Write-Output ("OK  {0}  ({1:N2} MB)  [{2} firmware]" -f $fi.FullName, ($fi.Length/1MB), $entries.Count)
