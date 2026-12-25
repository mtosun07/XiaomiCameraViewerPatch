#Requires -Version 7
# Checks that nothing in src reads the session of the app or can start an action of a camera, such as formatting its card,
# and that there is one way to the internet, without exceptions for a certificate that is not right.
param([string]$Source = (Join-Path (Split-Path $PSScriptRoot) 'src'))
$ErrorActionPreference = 'Stop'
$never = [ordered]@{
    '0x0*C66[0-9A-F]{3}\b' = 'an address of the session data'
    '0x0*866[0-9A-F]{3}\b' = 'an address of the session data, counted from the start of the EXE'
    'service_?token'       = 'a token of the account'
    'ssecurity'            = 'a key of the account'
    'user_?id'             = 'the account'
    'miotspec/action'      = 'the path for actions'
    'SECURITY_FLAG_IGNORE\w*|WINHTTP_OPTION_SECURITY_FLAGS|IGNORE_CERT\w*|WINHTTP_IGNORE\w*' = 'an exception for certificates'
    '\b(QNetwork\w*|Q(Tcp|Udp|Ssl|Local)Socket|QTcpServer|URLDownload\w*|InternetOpen\w*|wininet|urlmon|winsock2?|ws2_32|XMLHTTP)\b' = 'another way to the internet'
    'define\s+NET_TEST'    = 'the option of the tests'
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
# Requests to the internet are made in one place, to the addresses of one file. The address for reports is only shown and copied.
$net = @($files | Select-String -Pattern 'WinHttp|WINHTTP_' | ForEach-Object Filename | Sort-Object -Unique)
if (($net -join '|') -ne 'net.cpp') { Write-Host "Requests to the internet: $($net -join ', ')"; $bad++ }
$test = @($files | Select-String -CaseSensitive -Pattern 'NET_TEST' | ForEach-Object { "$($_.Filename) $($_.Line.Trim())" } | Sort-Object -Unique)
if (($test -join '|') -cne 'net.cpp #ifdef NET_TEST|net.h #ifdef NET_TEST') { Write-Host "The option of the tests: $($test -join ', ')"; $bad++ }
if ((Get-Content (Join-Path (Split-Path $Source) 'scripts\Build-Addon.ps1') -Raw) -match 'NET_TEST') { Write-Host 'The module is built with the option of the tests.'; $bad++ }
$other = @($files | Where-Object Name -NE 'update.json')
$hosts = @(@($other | Select-String -Pattern '\bhttps?:') + @($other | Where-Object { $_.Directory.Name -ne 'lang' } | Select-String -Pattern '\b[\w-]+\.(com|net|org|io)\b') | ForEach-Object { "$($_.Filename) $($_.Line.Trim())" } | Sort-Object -Unique)
if (($hosts -join '|') -cne 'net.cpp static const QString scheme = "https://";|report.cpp return QStringLiteral("https://github.com/mtosun07/XiaomiCameraViewerPatch/issues/new?template=settings-report.yml");') { Write-Host "Addresses outside of update.json: $($hosts -join ', ')"; $bad++ }
$update = Get-Content (Join-Path $Source 'settings\update.json') -Raw
foreach ($m in [regex]::Matches($update, '[a-z]+://[^/"]*')) { if ($m.Value -cnotin 'https://github.com', 'https://raw.githubusercontent.com') { Write-Host "update.json: $($m.Value)"; $bad++ } }
$sent = (($update | ConvertFrom-Json).redirects | Sort-Object) -join '|'
if ($sent -cne '*.githubusercontent.com|github.com') { Write-Host "update.json: the package may come from $sent"; $bad++ }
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
