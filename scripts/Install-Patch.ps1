<#
.SYNOPSIS
    Installs the files built by Build-Patch.ps1 into the app folder.
.DESCRIPTION
    Run as administrator, with the app closed.
    The original EXE is kept next to it as "Xiaomi Camera Viewer.exe.orig".
#>
#Requires -RunAsAdministrator
[CmdletBinding()]
param([string]$AppDir = 'C:\Program Files (x86)\Xiaomi\Xiaomi Camera Viewer')
$ErrorActionPreference = 'Stop'

$expected = '8C994A93ECE35CF21DE95B22964FC64C8C579E126F7719404FC6D894D4375442'   # original 1.5.3.2
$patched  = '8244475792F46B241AFE9AF31458DDD66EC5BEB0126C80A2A95EACA6529B98AE'   # patched 1.5.3.2, patch 1.1.0
$earlier  = @('04B4A9256B61D49194A3A70086264452F2E9DB1DDB3B7701BEDD35468AFDA75E')   # patch 1.0.0, replaced on update
$dist = Join-Path (Split-Path $PSScriptRoot -Parent) 'dist'
$exe  = Join-Path $AppDir 'Xiaomi Camera Viewer.exe'
$bak  = "$exe.orig"
$new  = Join-Path $dist 'Xiaomi Camera Viewer.exe'
$prof = Join-Path $dist 'c201_profiles.json'
function Get-Sha($p) { (Get-FileHash -LiteralPath $p -Algorithm SHA256).Hash }

if (Get-Process -Name 'Xiaomi Camera Viewer' -ErrorAction SilentlyContinue) { throw 'Close Xiaomi Camera Viewer first (also from the system tray).' }
foreach ($f in $new, $prof) { if (-not (Test-Path -LiteralPath $f)) { throw "Missing '$f'. Run Build-Patch.ps1 first." } }
if ((Get-Sha $new) -ne $patched) { throw 'The EXE in .\dist does not have the expected hash. Nothing changed.' }
$cur = Get-Sha $exe
if ($cur -ne $expected -and $cur -ne $patched -and $earlier -notcontains $cur) { throw "Unsupported installed EXE ($cur). Nothing changed." }
if (-not (Test-Path -LiteralPath $bak)) {
    if ($cur -ne $expected) { throw 'No backup found and the installed EXE is not the original. Nothing changed.' }
    Copy-Item -LiteralPath $exe $bak
}
if ((Get-Sha $bak) -ne $expected) { throw 'The backup does not match the original EXE. The installed EXE was not changed.' }

Copy-Item -LiteralPath $prof (Join-Path $AppDir 'c201_profiles.json') -Force
Copy-Item -LiteralPath $new $exe -Force
if ((Get-Sha $exe) -ne $patched) { Copy-Item -LiteralPath $bak $exe -Force; throw 'Copy failed. The original EXE was put back.' }
Write-Host 'Patch installed. The original EXE is kept as "Xiaomi Camera Viewer.exe.orig".' -ForegroundColor Green
