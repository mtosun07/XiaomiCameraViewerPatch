<#
.SYNOPSIS
    Builds the patched EXE and the camera profile list into .\dist.
.DESCRIPTION
    Reads the installed app and never modifies it. No administrator rights needed.
    Stops unless the source EXE is exactly version 1.5.3.2 (checked by SHA-256).
#>
[CmdletBinding()]
param([string]$AppDir = 'C:\Program Files (x86)\Xiaomi\Xiaomi Camera Viewer')
$ErrorActionPreference = 'Stop'
if (-not (Test-Path -LiteralPath $AppDir)) { throw "Xiaomi Camera Viewer not found in '$AppDir'. Use -AppDir to set its folder." }
$AppDir = (Resolve-Path -LiteralPath $AppDir).ProviderPath

$exeName  = 'Xiaomi Camera Viewer.exe'
$expected = '8C994A93ECE35CF21DE95B22964FC64C8C579E126F7719404FC6D894D4375442'   # original 1.5.3.2
$patched  = '94A15B486D1BB434BAFF5B6A55841733BBDC421E597D5EC82B178ABD7B5366E7'   # patched 1.5.3.2, patches 1.2.0 and 1.3.0
$dist     = Join-Path (Split-Path $PSScriptRoot -Parent) 'dist'

# Once the patch is installed, the original EXE is the .orig file.
$found = @("$exeName.orig", $exeName | ForEach-Object { Join-Path $AppDir $_ } | Where-Object { Test-Path -LiteralPath $_ })
if (-not $found) { throw "Xiaomi Camera Viewer not found in '$AppDir'. Use -AppDir to set its folder." }
foreach ($src in $found) {
    $hash = (Get-FileHash -LiteralPath $src -Algorithm SHA256).Hash
    if ($hash -eq $expected) { break }
}
if ($hash -ne $expected) { throw "Unsupported EXE ($hash). This patch only fits version 1.5.3.2." }

# --- EXE ---
$bytes = [IO.File]::ReadAllBytes($src)
$ascii = [Text.Encoding]::ASCII
function ConvertFrom-Hex([string]$s) { [byte[]]($s.Trim() -split '\s+' | ForEach-Object { [Convert]::ToByte($_, 16) }) }

# Full screen on monitors above or left of the primary one (see docs/TECHNICAL.md).
# 0x460055: the window's top edge was set to -1 instead of one pixel above its own monitor.
# 0x4600A3: leaving full screen moved a maximized window to (0,0), the primary monitor.
#           It now gets the work area of its own monitor, as the app's maximize button does.
$patches = @(
    @{ Why = 'skip the profile list download, use the local file'
       Off = 0xE755C;  Old = [byte[]](0xE8,0xDF,0xF5,0xFF,0xFF); New = [byte[]](0x33,0xC0,0x90,0x90,0x90) },
    @{ Why = 'read c201_profiles.json instead of device_profile.dll'
       Off = 0x8167C4; Old = $ascii.GetBytes("device_profile.dll`0"); New = $ascii.GetBytes("c201_profiles.json`0") },
    @{ Why = 'full screen: top edge relative to the monitor'
       Off = 0x5F455
       Old = (ConvertFrom-Hex '6A FF 8D 4D D0 FF 15 C0 37 52 00')
       New = (ConvertFrom-Hex 'FF 4D D4 90 90 90 90 90 90 90 90') },
    @{ Why = 'full screen: restore on the same monitor'
       Off = 0x5F4A3
       Old = (ConvertFrom-Hex '8B 4D FC FF 15 80 49 52 00 8B C8 FF 15 54 3B 52 00 50 8B 4D FC FF 15 80 49 52 00 8B C8 FF 15 58 3B 52 00 50 6A 00 6A 00 8B 4D FC FF 15 58 49 52 00')
       New = (ConvertFrom-Hex '83 EC 08 8B 4D FC 8B C4 50 FF 15 1C 46 52 00 83 EC 10 8B D4 50 52 FF 15 08 46 52 00 8B C8 FF 15 04 46 52 00 50 8B 4D FC FF 15 54 49 52 00 83 C4 18') },
    @{ Why = 'full screen: relocation table entries of the changed code'
       Off = 0x874732; Old = (ConvertFrom-Hex '5C 30'); New = (ConvertFrom-Hex '00 00') },
    @{ Why = 'full screen: relocation table entries of the changed code'
       Off = 0x87473C
       Old = (ConvertFrom-Hex 'A8 30 B0 30 BA 30 C2 30 D0 30')
       New = (ConvertFrom-Hex 'AE 30 BB 30 C3 30 CD 30 00 00') },
    @{ Why = 'load the add-on module libmiss.rec, which passes everything on to libmiss.dll'
       Off = 0x849D9A; Old = $ascii.GetBytes("libmiss.dll`0"); New = $ascii.GetBytes("libmiss.rec`0") }
)
foreach ($p in $patches) {
    if ($p.Old.Length -ne $p.New.Length) { throw 'Patch length mismatch.' }
    for ($i = 0; $i -lt $p.Old.Length; $i++) {
        if ($bytes[$p.Off + $i] -ne $p.Old[$i]) { throw ('Byte mismatch at 0x{0:X}.' -f ($p.Off + $i)) }
    }
    [Array]::Copy($p.New, 0, $bytes, $p.Off, $p.New.Length)
    Write-Host ('Patched 0x{0:X}: {1}' -f $p.Off, $p.Why)
}

# --- Profile list: the app's own list plus the entries of camera-profiles.json ---
$listFile = Join-Path $AppDir 'device_profile.dll'
if (-not (Test-Path -LiteralPath $listFile)) { throw 'device_profile.dll not found. Start the original app once, close it, then try again.' }
$json  = [IO.File]::ReadAllText($listFile)
$stock = @(($json | ConvertFrom-Json).devices)
if ($stock.Count -lt 1) { throw 'device_profile.dll holds no camera profiles.' }

$extra = [IO.File]::ReadAllText((Join-Path $PSScriptRoot 'camera-profiles.json')) | ConvertFrom-Json
$add = @()
foreach ($p in $extra) {
    if ($stock.model -contains $p.model) { Write-Host "Already in Xiaomi's list, kept as is: $($p.model)" }
    else { $add += $p | ConvertTo-Json -Compress -Depth 5 }
}
if ($add.Count -eq 0) {
    Write-Warning "Xiaomi's own list already has every camera of this patch. You may no longer need it."
} else {
    $end  = $json.LastIndexOf(']')
    $json = $json.Substring(0, $end) + ',' + ($add -join ',') + $json.Substring($end)
}
$after = @(($json | ConvertFrom-Json).devices)
if ($after.Count -ne $stock.Count + $add.Count) { throw 'The merged profile list is not valid.' }
foreach ($p in $extra) { if ($after.model -notcontains $p.model) { throw "Profile missing after the merge: $($p.model)" } }

$null = New-Item -ItemType Directory -Force $dist
$out = Join-Path $dist $exeName
[IO.File]::WriteAllBytes($out, $bytes)
[IO.File]::WriteAllText((Join-Path $dist 'c201_profiles.json'), $json, (New-Object Text.UTF8Encoding $false))
if ((Get-FileHash -LiteralPath $out -Algorithm SHA256).Hash -ne $patched) { throw 'The patched EXE does not have the expected hash. Do not install it.' }

Write-Host "Camera profiles: $($stock.Count) -> $($after.Count)"
Write-Host "Done. Output: $dist" -ForegroundColor Green
if (-not (Test-Path -LiteralPath (Join-Path $dist 'libmiss.rec'))) {
    Write-Host 'Still needed there: the add-on module libmiss.rec. Download it from the release page, or build it with Build-Addon.ps1.' -ForegroundColor Yellow
}
