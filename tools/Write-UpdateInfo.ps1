#Requires -Version 7
<#
.SYNOPSIS
    Writes, signs and checks updates.txt, which says which patch is the latest for each version of the app.
.DESCRIPTION
    The file has up to four lines with a signature, an empty line and a JSON text. A signature covers every byte after
    the empty line. The script makes no network connections.

    -Patch and -Remove change the text and take the signatures away; -Sign shows the text, asks and signs it.
    The keys are never committed. They are in files encrypted with a password. Their public parts are in
    src\settings\update.json of each Viewer version.
.PARAMETER Viewer
    The version of the app the entry is for, for example 1.5.3.2.
.PARAMETER Patch
    The latest version of the patch for it, for example 1.4.0.
.PARAMETER Package
    The published file: the ZIP of the release, or libmiss.rec for the releases without one.
.PARAMETER Notes
    A JSON file with the texts "en", "tr" and "zh" about what is new. Optional.
.PARAMETER Remove
    Takes the entry of this version of the app away.
.PARAMETER Sign
    Signs the file with the key in this file.
.PARAMETER NewKey
    Makes a new key, writes it to this file and adds its public part to the files with the keys.
.PARAMETER Number
    The number of the new key.
.PARAMETER Check
    Checks the signatures and every field of the file.
.PARAMETER Password
    The password of the key. The script asks for it if it is not given.
.PARAMETER File
    Default: updates.txt in the main folder of the repository.
.PARAMETER Keys
    The files with the public keys. Default: src\settings\update.json of each Viewer version.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory, ParameterSetName = 'Write')][Parameter(Mandatory, ParameterSetName = 'Remove')][string]$Viewer,
    [Parameter(Mandatory, ParameterSetName = 'Write')][string]$Patch,
    [Parameter(Mandatory, ParameterSetName = 'Write')][string]$Package,
    [Parameter(ParameterSetName = 'Write')][string]$Notes,
    [Parameter(Mandatory, ParameterSetName = 'Remove')][switch]$Remove,
    [Parameter(Mandatory, ParameterSetName = 'Sign')][string]$Sign,
    [Parameter(Mandatory, ParameterSetName = 'NewKey')][string]$NewKey,
    [Parameter(Mandatory, ParameterSetName = 'NewKey')][ValidateRange(1, 999)][int]$Number,
    [Parameter(Mandatory, ParameterSetName = 'Check')][switch]$Check,
    [Parameter(ParameterSetName = 'Sign')][Parameter(ParameterSetName = 'NewKey')][securestring]$Password,
    [string]$File,
    [string[]]$Keys
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
if (-not $File) { $File = Join-Path $root 'updates.txt' }
$File = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($File)
if (-not $Keys) { $Keys = @(Get-Item "$root\viewer-*\src\settings\update.json" | ForEach-Object FullName) }
$algorithm = 'ecdsa-p256-sha256'
$utf8 = [Text.UTF8Encoding]::new($false, $true)
$version3 = '^(0|[1-9]\d{0,4})(\.(0|[1-9]\d{0,4})){2}\z'
$version4 = '^(0|[1-9]\d{0,4})(\.(0|[1-9]\d{0,4})){3}\z'

function Get-Sha([byte[]]$bytes) { [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($bytes)) }

# The public keys of one file: number -> 64 bytes, X and Y.
function Get-PublicKey([string]$path) {
    $list = @{}
    foreach ($k in (Get-Content -LiteralPath $path -Raw | ConvertFrom-Json).keys) {
        $raw = [Convert]::FromBase64String($k.public)
        if ($k.algorithm -cne $algorithm -or $raw.Length -ne 64 -or $list.ContainsKey([int]$k.number)) { throw "${path}: key $($k.number) is not valid." }
        $list[[int]$k.number] = $raw
    }
    if (-not $list.Count) { throw "There are no keys in $path." }
    $list
}

function Test-Signature([byte[]]$text, [byte[]]$signature, [byte[]]$public) {
    $p = [Security.Cryptography.ECParameters]::new()
    $p.Curve = [Security.Cryptography.ECCurve]::CreateFromFriendlyName('nistP256')
    $q = [Security.Cryptography.ECPoint]::new(); $q.X = $public[0..31]; $q.Y = $public[32..63]; $p.Q = $q
    $key = [Security.Cryptography.ECDsa]::Create($p)
    try { $key.VerifyData($text, $signature, [Security.Cryptography.HashAlgorithmName]::SHA256, [Security.Cryptography.DSASignatureFormat]::IeeeP1363FixedFieldConcatenation) } finally { $key.Dispose() }
}

# The two parts of the file: the lines before the empty line, and the bytes after it.
function Read-Info([string]$path) {
    $bytes = [IO.File]::ReadAllBytes($path)
    if ($bytes.Length -gt 64KB) { throw 'The file is larger than 64 KB.' }
    if ($bytes -contains 13) { throw 'The file has a CR. Its lines end with LF only.' }
    if ($bytes.Length -ge 3 -and $bytes[0] -eq 0xEF -and $bytes[1] -eq 0xBB -and $bytes[2] -eq 0xBF) { throw 'The file begins with a byte order mark.' }
    $all = [Text.Encoding]::Latin1.GetString($bytes)        # one character for each byte
    if ($all.StartsWith("`n")) { $lines = @(); $at = 1 }
    else {
        $end = $all.IndexOf("`n`n")
        if ($end -lt 0) { throw 'There is no empty line after the signatures.' }
        $lines = @($all.Substring(0, $end).Split("`n")); $at = $end + 2
    }
    if ($at -ge $bytes.Length) { throw 'There is no text after the empty line.' }
    @{ Lines = $lines; Text = [byte[]]$bytes[$at..($bytes.Length - 1)] }
}

# The members of an object, each name once and no other name than these.
function Get-Field([Text.Json.JsonElement]$e, [string]$where, [string[]]$required, [string[]]$optional = @()) {
    if ($e.ValueKind -ne 'Object') { throw "$where is not an object." }
    $m = [Collections.Generic.Dictionary[string, object]]::new()
    foreach ($p in $e.EnumerateObject()) {
        if ($m.ContainsKey($p.Name)) { throw "${where}: '$($p.Name)' is there twice." }
        if ($p.Name -cnotin $required -and $p.Name -cnotin $optional) { throw "${where}: '$($p.Name)' is not known." }
        $m[$p.Name] = $p.Value
    }
    foreach ($r in $required) { if (-not $m.ContainsKey($r)) { throw "${where}: '$r' is missing." } }
    $m
}
function Get-FieldText([Text.Json.JsonElement]$e, [string]$where, [string]$pattern) {
    if ($e.ValueKind -ne 'String' -or $e.GetString() -cnotmatch $pattern) { throw "$where is not valid." }
    $e.GetString()
}

# Every field. Returns what the file says in short.
function Test-Text([byte[]]$text) {
    $doc = [Text.Json.JsonDocument]::Parse($utf8.GetString($text))
    try {
        $o = Get-Field $doc.RootElement 'The text' 'product', 'format', 'date', 'viewers'
        $null = Get-FieldText $o.product 'product' '^XiaomiCameraViewerPatch\z'
        if ($o.format.ValueKind -ne 'Number' -or $o.format.GetRawText() -cne '1') { throw 'format is not 1.' }
        $date = Get-FieldText $o.date 'date' '^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\dZ\z'
        $when = [DateTime]::ParseExact($date, "yyyy-MM-dd'T'HH:mm:ss'Z'", [Globalization.CultureInfo]::InvariantCulture, 'AssumeUniversal, AdjustToUniversal')
        if ($when -gt [DateTime]::UtcNow.AddDays(1)) { throw "date is in the future: $date" }
        if ($o.viewers.ValueKind -ne 'Array') { throw 'viewers is not a list.' }
        $seen = @()
        $short = @("date $date")
        foreach ($e in $o.viewers.EnumerateArray()) {
            $v = Get-Field $e 'An entry' ('viewer', 'patch', 'size', 'sha256', 'module') ('terms', 'notes')
            $name = Get-FieldText $v.viewer 'viewer' $version4
            if ($name -in $seen) { throw "There are two entries for $name." }
            $seen += $name
            $patchNow = Get-FieldText $v.patch "${name}: patch" $version3
            $size = 0
            if ($v.size.ValueKind -ne 'Number' -or -not $v.size.TryGetInt32([ref]$size) -or $size -lt 1 -or $size -gt 16MB) { throw "${name}: size is not valid." }
            $sha = Get-FieldText $v.sha256 "${name}: sha256" '^[0-9A-F]{64}\z'
            $module = Get-FieldText $v.module "${name}: module" '^[0-9A-F]{64}\z'
            foreach ($part in 'terms', 'notes') {
                if (-not $v.ContainsKey($part)) { continue }
                $l = Get-Field $v[$part] "${name}: $part" 'en', 'tr', 'zh'
                foreach ($k in $l.Keys) { $null = Get-FieldText $l[$k] "${name}: $part $k" $(if ($part -eq 'terms') { '^[0-9A-F]{64}\z' } else { '\A(?=[\s\S]*\S)[\s\S]{1,1000}\z' }) }
            }
            $short += "Viewer ${name}: patch $patchNow, $size bytes", "  SHA-256 of the file:   $sha", "  SHA-256 of the module: $module"
        }
        $short
    } finally { $doc.Dispose() }
}

# The signatures: each line has the right form, and for each file with keys one of them is valid.
function Test-Info([string]$path, [string[]]$keyFiles) {
    $info = Read-Info $path
    if (-not $info.Lines.Count) { throw 'The file is not signed.' }
    if ($info.Lines.Count -gt 4) { throw 'There are more than four signatures.' }
    if (-not $keyFiles) { throw 'There is no file with public keys.' }
    $signatures = foreach ($l in $info.Lines) {
        if ($l -cnotmatch '^signature ([a-z0-9-]+) ([1-9]\d{0,2}) ([A-Za-z0-9+/]+={0,2})\z') { throw "This line is not a signature: $l" }
        @{ Algorithm = $Matches[1]; Number = [int]$Matches[2]; Value = $Matches[3] }
    }
    foreach ($f in $keyFiles) {
        $public = Get-PublicKey $f
        $good = 0
        foreach ($s in $signatures) {
            if ($s.Algorithm -cne $algorithm -or -not $public.ContainsKey($s.Number)) { continue }
            $raw = [Convert]::FromBase64String($s.Value)
            if ($raw.Length -ne 64 -or -not (Test-Signature $info.Text $raw $public[$s.Number])) { throw "The signature with key $($s.Number) is wrong." }
            $good++
        }
        if (-not $good) { throw "There is no signature with a key of $f." }
    }
    Test-Text $info.Text
}

function Write-Text([byte[]]$text, [string[]]$lines) {
    $head = $utf8.GetBytes((@($lines) + '' -join "`n") + "`n")
    $part = "$File.new"
    [IO.File]::WriteAllBytes($part, [byte[]]($head + $text))
    [IO.File]::Move($part, $File, $true)
}

function Read-Password([string]$prompt) {
    $s = if ($Password) { $Password } else { Read-Host $prompt -AsSecureString }
    [Net.NetworkCredential]::new('', $s).Password
}

if ($NewKey) {
    $NewKey = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($NewKey)
    if ($NewKey.StartsWith("$root\", 'OrdinalIgnoreCase')) {
        & git -C $root check-ignore -q -- $NewKey 2>$null
        if ($LASTEXITCODE) { throw 'A key must not be in the repository, except in a folder that Git ignores.' }
    }
    if (Test-Path -LiteralPath $NewKey) { throw "$NewKey is already there." }
    if (-not $Keys) { throw 'Give the file for the public keys with -Keys.' }
    foreach ($f in $Keys) { if ((Test-Path -LiteralPath $f) -and (Get-PublicKey $f).ContainsKey($Number)) { throw "$f already has a key $Number." } }
    $secret = Read-Password "New password for key $Number (at least 14 characters)"
    if ($secret.Length -lt 14) { throw 'The password is too short.' }
    if (-not $Password -and (Read-Password 'The password again') -cne $secret) { throw 'The passwords are different.' }
    $key = [Security.Cryptography.ECDsa]::Create([Security.Cryptography.ECCurve]::CreateFromFriendlyName('nistP256'))
    try {
        $how = [Security.Cryptography.PbeParameters]::new('Aes256Cbc', [Security.Cryptography.HashAlgorithmName]::SHA256, 600000)
        [IO.File]::WriteAllText($NewKey, $key.ExportEncryptedPkcs8PrivateKeyPem($secret, $how) + "`n")
        $q = $key.ExportParameters($false).Q
    } finally { $key.Dispose() }
    $public = [Convert]::ToBase64String([byte[]]($q.X + $q.Y))
    foreach ($f in $Keys) {
        # The addresses in the file stay as they are.
        $all = if (Test-Path -LiteralPath $f) { Get-Content -LiteralPath $f -Raw | ConvertFrom-Json } else { [pscustomobject]@{} }
        $list = @(if ($all.PSObject.Properties['keys']) { $all.keys })
        $list += [pscustomobject][ordered]@{ number = $Number; algorithm = $algorithm; public = $public }
        [IO.File]::WriteAllText($f, (($all | Add-Member keys $list -Force -PassThru | ConvertTo-Json -Depth 5) -replace "`r", '') + "`n")
    }
    Write-Host "Key $Number is in $NewKey. Its public part: $public"
} elseif ($Sign) {
    $info = Read-Info $File
    Test-Text $info.Text | ForEach-Object { Write-Host $_ }
    if ((Read-Host 'Sign this? Type y') -ne 'y') { throw 'Not signed. Nothing changed.' }
    $pem = Get-Content -LiteralPath $Sign -Raw
    $key = [Security.Cryptography.ECDsa]::Create()
    try {
        try { $key.ImportFromEncryptedPem($pem, (Read-Password 'Password of the key')) } catch { throw 'The key could not be opened. Is the password right? Nothing changed.' }
        $q = $key.ExportParameters($false).Q
        $public = [Convert]::ToBase64String([byte[]]($q.X + $q.Y))
        $numbers = @(foreach ($f in $Keys) { $list = Get-PublicKey $f; $list.Keys | Where-Object { [Convert]::ToBase64String($list[$_]) -ceq $public } }) | Sort-Object -Unique
        if (@($numbers).Count -ne 1) { throw 'The public part of this key is not in the files with the keys. Nothing changed.' }
        $signature = $key.SignData($info.Text, [Security.Cryptography.HashAlgorithmName]::SHA256, [Security.Cryptography.DSASignatureFormat]::IeeeP1363FixedFieldConcatenation)
    } finally { $key.Dispose() }
    $lines = @($info.Lines | Where-Object { $_ -notlike "signature $algorithm $numbers *" }) + "signature $algorithm $numbers $([Convert]::ToBase64String($signature))"
    Write-Text $info.Text $lines
    $null = Test-Info $File $Keys
    Write-Host "Signed with key $numbers and checked: $File" -ForegroundColor Green
} elseif ($Check) {
    Test-Info $File $Keys | ForEach-Object { Write-Host $_ }
    Write-Host "$File is signed and complete."
} else {
    if ($Viewer -notmatch $version4) { throw "'$Viewer' is not a version of the app." }
    $entries = @()
    if (Test-Path -LiteralPath $File) {
        $old = (Read-Info $File).Text
        $null = Test-Text $old
        $entries = @(($utf8.GetString($old) | ConvertFrom-Json -DateKind String).viewers | Where-Object viewer -ne $Viewer)
    }
    if (-not $Remove) {
        if ($Patch -notmatch $version3) { throw "'$Patch' is not a version of the patch." }
        $bytes = [IO.File]::ReadAllBytes((Resolve-Path -LiteralPath $Package).ProviderPath)
        $entry = [ordered]@{ viewer = $Viewer; patch = $Patch; size = $bytes.Length; sha256 = Get-Sha $bytes; module = Get-Sha $bytes }
        if ($bytes[0] -eq 0x50 -and $bytes[1] -eq 0x4B) {
            # The module and the terms are taken from the ZIP itself.
            $zip = [IO.Compression.ZipArchive]::new([IO.MemoryStream]::new($bytes))
            try {
                $read = {
                    param($name)
                    $e = @($zip.Entries | Where-Object FullName -CEQ $name)
                    if ($e.Count -gt 1) { throw "$name is in the ZIP twice." }
                    if (-not $e.Count) { return }
                    $s = $e[0].Open(); $m = [IO.MemoryStream]::new(); $s.CopyTo($m); $s.Dispose(); Get-Sha $m.ToArray()
                }
                $entry.module = & $read 'dist/libmiss.rec'
                if (-not $entry.module) { throw 'There is no dist/libmiss.rec in the ZIP.' }
                $terms = [ordered]@{ en = & $read 'TERMS.md'; tr = & $read 'TERMS.tr.md'; zh = & $read 'TERMS.zh.md' }
                $have = @($terms.Values | Where-Object { $_ }).Count
                if ($have -eq 3) { $entry.terms = $terms } elseif ($have) { throw 'The terms are not in the ZIP in all three languages.' }
            } finally { $zip.Dispose() }
        }
        if ($Notes) { $n = Get-Content -LiteralPath $Notes -Raw | ConvertFrom-Json; $entry.notes = [ordered]@{ en = $n.en; tr = $n.tr; zh = $n.zh } }
        $entries += [pscustomobject]$entry
    }
    $entries = @($entries | Sort-Object { [version]$_.viewer })
    $all = [ordered]@{ product = 'XiaomiCameraViewerPatch'; format = 1; date = [DateTime]::UtcNow.ToString("yyyy-MM-dd'T'HH:mm:ss'Z'", [Globalization.CultureInfo]::InvariantCulture); viewers = $entries }
    $text = $utf8.GetBytes((($all | ConvertTo-Json -Depth 5) -replace "`r", '') + "`n")
    $short = Test-Text $text
    Write-Text $text @()
    $short | ForEach-Object { Write-Host $_ }
    Write-Host "Written without a signature: $File. Sign it with -Sign."
}
