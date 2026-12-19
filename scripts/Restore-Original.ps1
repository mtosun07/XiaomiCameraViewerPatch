<#
.SYNOPSIS
    Puts the original EXE back and removes the files the patch added.
.DESCRIPTION
    Run as administrator, with the app closed.
#>
#Requires -RunAsAdministrator
[CmdletBinding()]
param([string]$AppDir = 'C:\Program Files (x86)\Xiaomi\Xiaomi Camera Viewer')
$ErrorActionPreference = 'Stop'

$expected = '8C994A93ECE35CF21DE95B22964FC64C8C579E126F7719404FC6D894D4375442'   # original 1.5.3.2
$patched  = @(
    '8244475792F46B241AFE9AF31458DDD66EC5BEB0126C80A2A95EACA6529B98AE'   # patch 1.1.0
    '04B4A9256B61D49194A3A70086264452F2E9DB1DDB3B7701BEDD35468AFDA75E'   # patch 1.0.0
)
$exe = Join-Path $AppDir 'Xiaomi Camera Viewer.exe'
$bak = "$exe.orig"
function Get-Sha($p) { (Get-FileHash -LiteralPath $p -Algorithm SHA256).Hash }

if (Get-Process -Name 'Xiaomi Camera Viewer' -ErrorAction SilentlyContinue) { throw 'Close Xiaomi Camera Viewer first (also from the system tray).' }
$cur = Get-Sha $exe
if ($patched -contains $cur) {
    if (-not (Test-Path -LiteralPath $bak)) { throw 'Backup not found. Reinstall the app from its official source instead.' }
    if ((Get-Sha $bak) -ne $expected) { throw 'The backup is not the original EXE. Nothing changed.' }
    Copy-Item -LiteralPath $bak $exe -Force
    if ((Get-Sha $exe) -ne $expected) { throw 'Restore failed. The backup was kept.' }
} elseif ($cur -ne $expected) {
    # A different version, for example after an app update: never overwrite it with the old EXE.
    throw "The installed EXE is not the patched 1.5.3.2 build ($cur). Nothing changed."
}
foreach ($f in (Join-Path $AppDir 'c201_profiles.json'), $bak) {
    if (Test-Path -LiteralPath $f) { Remove-Item -LiteralPath $f }
}
Write-Host 'The original EXE is in place and the patch files are removed.' -ForegroundColor Green
