#Requires -Version 7
# Checks that nothing in src reads the session of the app or can start an action of a camera, such as formatting its card.
param([string]$Source = (Join-Path (Split-Path $PSScriptRoot) 'src'))
$ErrorActionPreference = 'Stop'
$never = [ordered]@{
    '0x0*C66[0-9A-F]{3}\b' = 'an address of the session data'
    '0x0*866[0-9A-F]{3}\b' = 'an address of the session data, counted from the start of the EXE'
    'service_?token'       = 'a token of the account'
    'ssecurity'            = 'a key of the account'
    'user_?id'             = 'the account'
    'miotspec/action'      = 'the path for actions'
}
$files = @(Get-ChildItem $Source -Recurse -File)
if (-not $files) { throw "There are no files in $Source." }
$bad = 0
foreach ($f in $files) {
    $text = [IO.File]::ReadAllText($f.FullName)
    foreach ($n in $never.Keys) {
        # Invariant: in Turkish, "I" is not the capital letter of "i", and "userId" would not be found.
        foreach ($m in [regex]::Matches($text, $n, 'IgnoreCase, CultureInvariant')) { Write-Host "$($f.Name):$($text.Substring(0, $m.Index).Split("`n").Count): $($m.Value) is $($never[$n])"; $bad++ }
    }
}
# The name of the account is only read where it is made shorter for a narrow window.
$names = @($files | Select-String -Pattern 'user_name' | ForEach-Object Filename | Sort-Object -Unique)
if (($names -join '|') -ne 'titlebar.cpp') { Write-Host "The name of the account: $($names -join ', ')"; $bad++ }
# There are two paths for requests, in one place.
$paths = @($files | Select-String -CaseSensitive -Pattern '"/(miotspec|home|device|common|homeroom)/[^"]*"' -AllMatches | ForEach-Object { foreach ($x in $_.Matches) { "$($_.Filename) $($x.Value)" } } | Sort-Object -Unique)
if (($paths -join '|') -ne 'cloud.cpp "/miotspec/prop/get"|cloud.cpp "/miotspec/prop/set"') { Write-Host "Paths of requests: $($paths -join ', ')"; $bad++ }
# The version stands in one file, and this folder has the name of the Viewer version.
$version = Get-Content (Join-Path $Source 'version.h') -Raw
$viewer = [regex]::Match($version, '(?m)^#define VIEWER_VERSION "([0-9.]+)"').Groups[1].Value
$patch = [regex]::Match($version, '(?m)^#define PATCH_VERSION "([0-9.]+)"').Groups[1].Value
$numbers = [regex]::Match($version, '(?m)^#define PATCH_VERSION_NUMBERS ([0-9,]+)').Groups[1].Value
if ($patch -notmatch '^\d+\.\d+\.\d+$' -or $numbers -ne "$($patch.Replace('.', ',')),0") { Write-Host "version.h: PATCH_VERSION is '$patch', PATCH_VERSION_NUMBERS is '$numbers'"; $bad++ }
$folder = Split-Path (Split-Path $PSScriptRoot) -Leaf
if ($folder -ne "viewer-$viewer") { Write-Host "version.h: VIEWER_VERSION is '$viewer', the folder is $folder"; $bad++ }
Write-Host "$($files.Count) source files, $bad problems"
if ($bad) { throw "$bad problems in the source." }
