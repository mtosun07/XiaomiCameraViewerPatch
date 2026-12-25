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
$AppDir = (Resolve-Path -LiteralPath $AppDir).ProviderPath

$expected = '8C994A93ECE35CF21DE95B22964FC64C8C579E126F7719404FC6D894D4375442'   # original 1.5.3.2
$patched  = @(
    '94A15B486D1BB434BAFF5B6A55841733BBDC421E597D5EC82B178ABD7B5366E7'   # patches 1.2.0 and 1.3.0
    '8244475792F46B241AFE9AF31458DDD66EC5BEB0126C80A2A95EACA6529B98AE'   # patch 1.1.0
    '04B4A9256B61D49194A3A70086264452F2E9DB1DDB3B7701BEDD35468AFDA75E'   # patch 1.0.0
)
$exe = Join-Path $AppDir 'Xiaomi Camera Viewer.exe'
$bak = "$exe.orig"
function Get-Sha($p) { (Get-FileHash -LiteralPath $p -Algorithm SHA256).Hash }
# Copied under another name first and checked there, so an interruption never leaves half a file in place.
function Copy-Checked([string]$from, [string]$to, [string]$sha) {
    $part = "$to.new"
    try {
        Copy-Item -LiteralPath $from $part -Force
        if ((Get-Sha $part) -ne $sha) { throw "'$from' was not copied correctly." }
        if (Test-Path -LiteralPath $to) {
            try { [IO.File]::Replace($part, $to, [NullString]::Value) }
            catch { if (Test-Path -LiteralPath $to) { throw } }     # Windows can fail after it has removed the old file
        }
        if (-not (Test-Path -LiteralPath $to)) { [IO.File]::Move($part, $to) }
    } finally { if ((Test-Path -LiteralPath $to) -and (Test-Path -LiteralPath $part)) { Remove-Item -LiteralPath $part -Force } }
}

if (Get-Process -Name 'Xiaomi Camera Viewer' -ErrorAction SilentlyContinue) { throw 'Close Xiaomi Camera Viewer first. If its window is closed already, end "Xiaomi Camera Viewer" in the Task Manager.' }
$cur = if (Test-Path -LiteralPath $exe) { Get-Sha $exe }     # a virus scanner may have taken it away
if (-not $cur -or $patched -contains $cur) {
    if (-not (Test-Path -LiteralPath $bak)) { throw 'Backup not found. Reinstall the app from its official source instead.' }
    if ((Get-Sha $bak) -ne $expected) { throw 'The backup is not the original EXE. Nothing changed.' }
    try { Copy-Checked $bak $exe $expected } catch { throw "Restore failed. The installed EXE was not changed and the backup was kept. $($_.Exception.Message)" }
} elseif ($cur -ne $expected) {
    # A different version, for example after an app update: never overwrite it with the old EXE.
    throw "The installed EXE is not the patched 1.5.3.2 build ($cur). Nothing changed."
}
foreach ($f in (Join-Path $AppDir 'c201_profiles.json'), (Join-Path $AppDir 'libmiss.rec'), $bak,
    "$exe.new", "$bak.new", (Join-Path $AppDir 'c201_profiles.json.new'), (Join-Path $AppDir 'libmiss.rec.new'), (Join-Path $AppDir 'libmiss.rec.old')) {
    if (Test-Path -LiteralPath $f) { Remove-Item -LiteralPath $f }
}
Write-Host 'The original EXE is in place and the patch files are removed.' -ForegroundColor Green
