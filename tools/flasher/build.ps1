# Rebuilds ESP_Engine-flasher.html from flash-template.html + esptool.mjs + the
# staged firmware under fw\<version>\<chip>\ (chip = c6 | esp32 | s3). The page lets
# you pick a firmware VERSION, reads the connected chip, and flashes the matching
# build (Web Serial, offline, self-contained).
#
# Stage firmware after building each target (from the project root), e.g. for v1.0.0:
#   idf.py set-target esp32c6 ; idf.py build
#     copy build\bootloader\bootloader.bin, build\partition_table\partition-table.bin,
#          build\ESP_Engine.bin   ->  tools\flasher\fw\1.0.0\c6\
#   idf.py set-target esp32    ; idf.py build   (same three -> tools\flasher\fw\1.0.0\esp32\)
#   idf.py set-target esp32s3  ; idf.py build   (same three -> tools\flasher\fw\1.0.0\s3\)
# A future release just adds a new folder, e.g. fw\1.1.0\c6\, and reruns this script.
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

# Per-chip metadata. blOffset = 0 (C6/C3/S3: bootloader @0x0) or 4096 (ESP32: @0x1000).
# partition-table @0x8000 (32768), factory app @0x30000 (196608) per partitions.csv.
$CHIPS = [ordered]@{
  c6    = @{ chip = 'ESP32-C6'; label = 'ESP_Engine - ESP32-C6';    desc = 'Control engine + wiresheet + BACnet/IP';                           blOffset = 0 }
  esp32 = @{ chip = 'ESP32';    label = 'ESP_Engine - ESP32-WROOM'; desc = 'Control engine + wiresheet + BACnet/IP + DAC AnalogOutput';         blOffset = 4096 }
  s3    = @{ chip = 'ESP32-S3'; label = 'ESP_Engine - ESP32-S3';    desc = 'Control engine + wiresheet + BACnet/IP (onboard WS2812 on GPIO48)'; blOffset = 0 }
}

$fwroot = Join-Path $here 'fw'
$verDirs = Get-ChildItem -Path $fwroot -Directory -ErrorAction SilentlyContinue | Where-Object { $_.Name -match '^\d' }
if (-not $verDirs) { throw "No version folders in $fwroot (expected fw\<version>\<chip>\). Stage a build first." }
# newest version first
$versions = $verDirs.Name | Sort-Object { [version]$_ } -Descending

$verList = @()
$buildEntries = @()
foreach ($v in $versions) {
  $chipEntries = @()
  foreach ($k in $CHIPS.Keys) {
    $dir = Join-Path (Join-Path $fwroot $v) $k
    $ap  = Join-Path $dir 'ESP_Engine.bin'
    if (-not (Test-Path $ap)) { continue }
    $meta = $CHIPS[$k]
    $bl = Join-Path $dir 'bootloader.bin'
    $pt = Join-Path $dir 'partition-table.bin'
    $parts = "[{addr:$($meta.blOffset),b64:`"$(B64 $bl)`"},{addr:32768,b64:`"$(B64 $pt)`"},{addr:196608,b64:`"$(B64 $ap)`"}]"
    $chipEntries += "$k`:{chip:`"$($meta.chip)`",label:`"$($meta.label)`",desc:`"$($meta.desc)`",parts:$parts}"
    Write-Output ("  + {0} / {1,-5}  ({2:N2} MB app)" -f $v, $k, ((Get-Item $ap).Length / 1MB))
  }
  if ($chipEntries.Count -gt 0) {
    $verList      += "`"$v`""
    $buildEntries += "`"$v`":{" + ($chipEntries -join ',') + "}"
  }
}
if ($verList.Count -eq 0) { throw "No firmware staged under any fw\<version>\<chip>\ (need ESP_Engine.bin)." }

$fw = 'window.FW={versions:[' + ($verList -join ',') + '],builds:{' + ($buildEntries -join ',') + '}};'

$tpl = [IO.File]::ReadAllText((Join-Path $here 'flash-template.html'))
$tpl = $tpl.Replace('/*__ESPTOOL__*/', $esptool).Replace('/*__FW__*/', $fw)
[IO.File]::WriteAllText($out, $tpl, (New-Object System.Text.UTF8Encoding($false)))
$fi = Get-Item $out
Write-Output ("OK  {0}  ({1:N2} MB)  [{2} version(s)]" -f $fi.FullName, ($fi.Length / 1MB), $verList.Count)
