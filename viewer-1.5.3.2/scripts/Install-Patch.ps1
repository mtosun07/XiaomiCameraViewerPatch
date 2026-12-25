<#
.SYNOPSIS
    Installs the files built by Build-Patch.ps1 and the add-on module libmiss.rec into the app folder.
.DESCRIPTION
    Run as administrator, with the app closed.
    The original EXE is kept next to it as "Xiaomi Camera Viewer.exe.orig".
    Shows the SHA-256 hash of the module and asks before anything is changed. If
    libmiss.rec.sha256 is in .\dist too, the hash has to match it.
#>
#Requires -RunAsAdministrator
[CmdletBinding()]
param([string]$AppDir = 'C:\Program Files (x86)\Xiaomi\Xiaomi Camera Viewer')
$ErrorActionPreference = 'Stop'
$AppDir = (Resolve-Path -LiteralPath $AppDir).ProviderPath

$expected = '8C994A93ECE35CF21DE95B22964FC64C8C579E126F7719404FC6D894D4375442'   # original 1.5.3.2
$patched  = '94A15B486D1BB434BAFF5B6A55841733BBDC421E597D5EC82B178ABD7B5366E7'   # patched 1.5.3.2, patches 1.2.0 and 1.3.0
$earlier  = @(                                                                   # replaced on update
    '8244475792F46B241AFE9AF31458DDD66EC5BEB0126C80A2A95EACA6529B98AE'   # patch 1.1.0
    '04B4A9256B61D49194A3A70086264452F2E9DB1DDB3B7701BEDD35468AFDA75E'   # patch 1.0.0
)
$dist = Join-Path (Split-Path $PSScriptRoot -Parent) 'dist'
$exe  = Join-Path $AppDir 'Xiaomi Camera Viewer.exe'
$bak  = "$exe.orig"
$new  = Join-Path $dist 'Xiaomi Camera Viewer.exe'
$prof = Join-Path $dist 'c201_profiles.json'
$mod  = Join-Path $dist 'libmiss.rec'
$rec  = Join-Path $AppDir 'libmiss.rec'
function Get-Sha($p) { (Get-FileHash -LiteralPath $p -Algorithm SHA256).Hash }
function Test-Dll32($p) {                                       # the app does not start with anything else
    $b = [IO.File]::ReadAllBytes($p)
    if ($b.Length -lt 0x200 -or $b[0] -ne 0x4D -or $b[1] -ne 0x5A) { return $false }
    $pe = [BitConverter]::ToInt32($b, 0x3C)
    if ($pe -lt 0 -or $pe -gt $b.Length - 24 -or [BitConverter]::ToUInt32($b, $pe) -ne 0x4550) { return $false }
    [BitConverter]::ToUInt16($b, $pe + 4) -eq 0x14C -and ([BitConverter]::ToUInt16($b, $pe + 22) -band 0x2000) -ne 0
}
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
foreach ($f in $new, $prof) { if (-not (Test-Path -LiteralPath $f)) { throw "Missing '$f'. Run Build-Patch.ps1 first." } }
if (-not (Test-Path -LiteralPath $mod)) { throw "Missing '$mod'. Download it from the release page, or build it with Build-Addon.ps1." }
if (-not (Test-Dll32 $mod)) { throw 'libmiss.rec in .\dist is damaged or not the add-on module. Nothing changed.' }
if ((Get-Sha $new) -ne $patched) { throw 'The EXE in .\dist does not have the expected hash. Nothing changed.' }
if (-not (Test-Path -LiteralPath $exe)) { throw "'$exe' is missing. Run Restore-Original.ps1 to put the original back." }
$cur = Get-Sha $exe
if ($cur -ne $expected -and $cur -ne $patched -and $earlier -notcontains $cur) { throw "Unsupported installed EXE ($cur). Nothing changed." }
$backup = (Test-Path -LiteralPath $bak) -and (Get-Sha $bak) -eq $expected
if (-not $backup -and $cur -ne $expected) { throw 'There is no good backup and the installed EXE is not the original. Nothing changed.' }

$modHash = Get-Sha $mod
$list = "$mod.sha256"
if ((Test-Path -LiteralPath $list) -and ((Get-Content -LiteralPath $list -Raw).Trim() -split '\s+')[0] -ne $modHash) {
    throw "libmiss.rec does not match libmiss.rec.sha256 ($modHash). Nothing changed."
}
Write-Host "Add-on module: SHA-256 $modHash"
Write-Host 'The module runs with administrator rights. Compare the hash with the release page, or with the output of your own build.'
if ((Read-Host 'Is it the same? Type y to install') -ne 'y') { throw 'Not confirmed. Nothing changed.' }

# The EXE comes last: it does not start without the module.
try {
    if (-not $backup) { Copy-Checked $exe $bak $expected }
    Copy-Checked $prof (Join-Path $AppDir 'c201_profiles.json') (Get-Sha $prof)
    Copy-Checked $mod $rec $modHash
    Copy-Checked $new $exe $patched
} catch { throw "Copy failed. The installed EXE was not changed. $($_.Exception.Message)" }
foreach ($f in "$rec.new", "$rec.old") {                        # of an update from inside the app
    try { if (Test-Path -LiteralPath $f) { Remove-Item -LiteralPath $f -Force } } catch { Write-Warning "'$f' could not be deleted. It is not needed any more." }
}
Write-Host 'Patch installed. The original EXE is kept as "Xiaomi Camera Viewer.exe.orig".' -ForegroundColor Green
