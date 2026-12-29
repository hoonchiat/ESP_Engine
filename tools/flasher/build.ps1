# Rebuilds ESP_Engine-flasher.html from flash-template.html + esptool.mjs + the
# staged ESP32-S3 firmware under fw\<version>\s3\. The page is self-contained and
# works offline (Web Serial). Only 2.x and later: for 1.x use the page of release v1.8.3.
#
# Stage firmware after building (from the project root), e.g. for v2.1.0:
#   idf.py set-target esp32s3 ; idf.py build
#     copy build\bootloader\bootloader.bin, build\partition_table\partition-table.bin,
#          build\ESP_Engine.bin   ->  tools\flasher\fw\2.1.0\s3\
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

# bootloader @0x0, partition-table @0x8000, factory app @0x30000: see partitions.csv
$PARTS = [ordered]@{ 'bootloader.bin' = 0; 'partition-table.bin' = 32768; 'ESP_Engine.bin' = 196608 }

$fwroot = Join-Path $here 'fw'
$versions = Get-ChildItem -Path $fwroot -Directory -ErrorAction SilentlyContinue |
  Where-Object { $_.Name -match '^\d+\.\d+\.\d+$' -and ([version]$_.Name).Major -ge 2 -and (Test-Path (Join-Path $_.FullName 's3/ESP_Engine.bin')) } |
  ForEach-Object { $_.Name } | Sort-Object { [version]$_ } -Descending      # newest first
if (-not $versions) { throw "No 2.x firmware in $fwroot (expected fw\<version>\s3\ESP_Engine.bin). Stage a build first." }

$verList = @()
$buildEntries = @()
foreach ($v in $versions) {
  $parts = foreach ($f in $PARTS.Keys) {
    $p = Join-Path (Join-Path (Join-Path $fwroot $v) 's3') $f
    "{addr:$($PARTS[$f]),md5:`"$((Get-FileHash -Algorithm MD5 $p).Hash.ToLower())`",b64:`"$(B64 $p)`"}"
  }
  $verList      += "`"$v`""
  $buildEntries += "`"$v`":[" + ($parts -join ',') + "]"
  Write-Output ("  + {0}  ({1:N2} MB app)" -f $v, ((Get-Item $p).Length / 1MB))
}

$fw = 'window.FW={versions:[' + ($verList -join ',') + '],builds:{' + ($buildEntries -join ',') + '}};'

$tpl = [IO.File]::ReadAllText((Join-Path $here 'flash-template.html'))
$tpl = $tpl.Replace('/*__ESPTOOL__*/', $esptool).Replace('/*__FW__*/', $fw)
[IO.File]::WriteAllText($out, $tpl, (New-Object System.Text.UTF8Encoding($false)))
$fi = Get-Item $out
Write-Output ("OK  {0}  ({1:N2} MB)  [{2} version(s)]" -f $fi.FullName, ($fi.Length / 1MB), $verList.Count)
