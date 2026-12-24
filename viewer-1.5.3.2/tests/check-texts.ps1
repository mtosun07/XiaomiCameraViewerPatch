#Requires -Version 7
# Checks the texts in src\lang: every text of the window is there, and the placeholders match.
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$bad = 0
$source = (Get-ChildItem "$root\src\*.cpp" | ForEach-Object { Get-Content $_ -Raw -Encoding UTF8 }) -join "`n"
$used = [regex]::Matches($source, '\bT\("([^"]*)"\)') | ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique
function Get-Marks([string]$s) { ([regex]::Matches($s, '%\d') | ForEach-Object Value | Sort-Object) -join ' ' }
foreach ($lang in 'tr', 'zh') {
    $json = Get-Content "$root\src\lang\$lang.json" -Raw | ConvertFrom-Json -AsHashtable
    $have = @($json.window.GetEnumerator())
    foreach ($u in $used) { if ($u -cnotin $have.Key) { Write-Host "$lang.json: missing '$u'"; $bad++ } }
    foreach ($h in $have) { if ($h.Key -cnotin $used) { Write-Host "$lang.json: not used '$($h.Key)'"; $bad++ } }
    $all = $have
    if ($json.app) { $all += $json.app.Values | ForEach-Object { $_.GetEnumerator() } }
    foreach ($h in $all) {
        if (-not $h.Value) { Write-Host "$lang.json: empty '$($h.Key)'"; $bad++ }
        elseif ((Get-Marks $h.Key) -ne (Get-Marks $h.Value)) { Write-Host "$lang.json: placeholders differ in '$($h.Key)'"; $bad++ }
    }
}
Write-Host "$($used.Count) window texts, $bad problems"
if ($bad) { throw "$bad problems in the texts." }
