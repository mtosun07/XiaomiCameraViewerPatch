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

$exeName  = 'Xiaomi Camera Viewer.exe'
$expected = '8C994A93ECE35CF21DE95B22964FC64C8C579E126F7719404FC6D894D4375442'   # original 1.5.3.2
$patched  = '04B4A9256B61D49194A3A70086264452F2E9DB1DDB3B7701BEDD35468AFDA75E'   # patched 1.5.3.2
$dist     = Join-Path (Split-Path $PSScriptRoot -Parent) 'dist'

# Once the patch is installed, the original EXE is the .orig file.
$src = Join-Path $AppDir "$exeName.orig"
if (-not (Test-Path -LiteralPath $src)) { $src = Join-Path $AppDir $exeName }
if (-not (Test-Path -LiteralPath $src)) { throw "Xiaomi Camera Viewer not found in '$AppDir'. Use -AppDir to set its folder." }
$hash = (Get-FileHash -LiteralPath $src -Algorithm SHA256).Hash
if ($hash -ne $expected) { throw "Unsupported EXE ($hash). This patch only fits version 1.5.3.2." }

# --- EXE ---
$bytes = [IO.File]::ReadAllBytes($src)
$ascii = [Text.Encoding]::ASCII
$patches = @(
    @{ Why = 'skip the profile list download, use the local file'
       Off = 0xE755C;  Old = [byte[]](0xE8,0xDF,0xF5,0xFF,0xFF); New = [byte[]](0x33,0xC0,0x90,0x90,0x90) },
    @{ Why = 'read c201_profiles.json instead of device_profile.dll'
       Off = 0x8167C4; Old = $ascii.GetBytes("device_profile.dll`0"); New = $ascii.GetBytes("c201_profiles.json`0") }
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
