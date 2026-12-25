#Requires -Version 7
<#
.SYNOPSIS
    Tests Write-UpdateInfo.ps1 with keys that are made for the test and thrown away.
#>
$ErrorActionPreference = 'Stop'
$tool = Join-Path $PSScriptRoot 'Write-UpdateInfo.ps1'
$dir = (New-Item -ItemType Directory (Join-Path ([IO.Path]::GetTempPath()) "update-info-$PID-$([Guid]::NewGuid().ToString('N'))")).FullName
$file = "$dir\updates.txt"; $keys = "$dir\update.json"
$utf8 = [Text.UTF8Encoding]::new($false)
$script:checks = 0; $script:failed = 0
function Assert-That($ok, [string]$what) { $script:checks++; if (-not $ok) { $script:failed++; Write-Host "FAIL $what" } }
# Runs the tool and returns the message of its error, or nothing. The answer is for the question before it signs.
function Invoke-Tool([hashtable]$with, [string]$answer = 'y') {
    Set-Item function:Read-Host ([scriptblock]::Create("'$answer'"))
    try { & $tool -File $file -Keys $keys @with 6>$null | Out-Null } catch { return $_.Exception.Message }
}
function Get-Password([string]$s) { $p = [securestring]::new(); foreach ($c in $s.ToCharArray()) { $p.AppendChar($c) }; $p }
function Get-Secret([int]$number) { $k = [Security.Cryptography.ECDsa]::Create(); $k.ImportFromEncryptedPem((Get-Content "$dir\$number.pem" -Raw), 'a password for the test'); $k }
# The file for any text, signed here and not by the tool.
function Write-Signed([string]$text, [int]$with = 1, [int]$number = $with, [string]$before = '') {
    $k = Get-Secret $with; $b = $utf8.GetBytes($text)
    $line = "signature ecdsa-p256-sha256 $number $([Convert]::ToBase64String($k.SignData($b, [Security.Cryptography.HashAlgorithmName]::SHA256)))"; $k.Dispose()
    [IO.File]::WriteAllBytes($file, [byte[]]($utf8.GetBytes("$before$line`n`n") + $b))
}
function Assert-Refused([string]$what, [string]$message) { $e = Invoke-Tool @{ Check = $true }; Assert-That ($e -like "*$message*") "$what`: '$e'" }
function Assert-Good([string]$what) { $e = Invoke-Tool @{ Check = $true }; Assert-That (-not $e) "$what`: '$e'" }

try {
    $password = Get-Password 'a password for the test'
    foreach ($n in 1, 2) { $e = Invoke-Tool @{ NewKey = "$dir\$n.pem"; Number = $n; Password = $password }; Assert-That (-not $e) "new key $n`: $e"; if ($n -eq 1) { Get-Content $keys -Raw | ConvertFrom-Json | Add-Member @{ info = 'https://x/%1'; list = @('*.b') } -PassThru | ConvertTo-Json -Depth 5 | Set-Content $keys } }
    $all = Get-Content $keys -Raw | ConvertFrom-Json; Assert-That ($all.info -ceq 'https://x/%1' -and ($all.list -join '|') -ceq '*.b' -and ($all.keys.number -join '|') -ceq '1|2') 'a new key leaves the rest of the file'
    Assert-That ((Get-Content "$dir\1.pem" -Raw) -like '-----BEGIN ENCRYPTED PRIVATE KEY-----*') 'the key is encrypted'
    Assert-That ((Invoke-Tool @{ NewKey = "$dir\3.pem"; Number = 3; Password = (Get-Password '13 characters') }) -like '*too short*' -and -not (Test-Path "$dir\3.pem")) 'a short password'
    Assert-That ((Invoke-Tool @{ NewKey = "$dir\1.pem"; Number = 3; Password = $password }) -like '*already there*') 'a key is not overwritten'
    Assert-That ((Invoke-Tool @{ NewKey = "$dir\3.pem"; Number = 2; Password = $password }) -like '*already has a key 2*') 'a number is used once'
    Assert-That ((Invoke-Tool @{ NewKey = "$PSScriptRoot\3.pem"; Number = 3; Password = $password }) -like '*must not be in the repository*' -and -not (Test-Path "$PSScriptRoot\3.pem")) 'no key in the repository'

    # Written, signed, checked.
    [IO.File]::WriteAllBytes("$dir\libmiss.rec", [byte[]](1..200))
    $sha = (Get-FileHash "$dir\libmiss.rec").Hash
    Assert-That (-not (Invoke-Tool @{ Viewer = '1.5.3.2'; Patch = '1.3.0'; Package = "$dir\libmiss.rec" })) 'written'
    Assert-Refused 'without a signature' 'is not signed'
    $unsigned = [IO.File]::ReadAllBytes($file)
    Assert-That ((Invoke-Tool @{ Sign = "$dir\1.pem"; Password = $password } 'n') -like '*Not signed*') 'the question is answered with n'
    Assert-That ((Invoke-Tool @{ Sign = "$dir\1.pem"; Password = (Get-Password 'a wrong password') }) -like '*could not be opened*') 'a wrong password'
    Assert-That (-not (Compare-Object $unsigned ([IO.File]::ReadAllBytes($file)) -SyncWindow 0)) 'the file is as before'
    Assert-That (-not (Invoke-Tool @{ Sign = "$dir\1.pem"; Password = $password })) 'signed'
    Assert-Good 'the signed file'
    $good = [IO.File]::ReadAllBytes($file); $goodText = $utf8.GetString($good); $text = $goodText.Substring($goodText.IndexOf("`n`n") + 2)
    $entry = ($text | ConvertFrom-Json).viewers[0]
    Assert-That ($entry.viewer -eq '1.5.3.2' -and $entry.patch -eq '1.3.0' -and $entry.size -eq 200 -and $entry.sha256 -ceq $sha -and $entry.module -ceq $sha) 'the values of the entry'

    # Changed after it was signed: one bit at every place of the text, and more.
    $passed = 0; $start = $goodText.IndexOf("`n`n") + 2
    $places = @($start..($good.Length - 1) | Where-Object { ($_ - $start) % 7 -eq 0 }) + ($good.Length - 1)
    foreach ($i in $places) { $b = [byte[]]$good.Clone(); $b[$i] = $b[$i] -bxor 1; [IO.File]::WriteAllBytes($file, $b); if (-not (Invoke-Tool @{ Check = $true })) { $passed++ } }
    Assert-That ($passed -eq 0) "$passed of $($places.Count) changed files were accepted"
    foreach ($c in @(
            @('another patch', '"1.3.0"', '"1.3.1"', 'signature with key 1 is wrong'), @('a space more', '"format": 1', '"format":  1', 'signature with key 1 is wrong'), @('a line more', "}`n", "}`n`n", 'signature with key 1 is wrong'),
            @('CR', "`n", "`r`n", 'has a CR'), @('the number of the other key', 'sha256 1 ', 'sha256 2 ', 'signature with key 2 is wrong'), @('an unknown key', 'sha256 1 ', 'sha256 3 ', 'no signature with a key of'),
            @('an unknown algorithm', 'ecdsa-p256-sha256', 'ml-dsa-65', 'no signature with a key of'), @('no empty line', "`n`n", "`n", 'no empty line'), @('not a signature', 'signature ', 'signed ', 'not a signature'))) {
        $changed = $goodText.Replace($c[1], $c[2]); Assert-That ($changed -cne $goodText) "$($c[0]): nothing was changed"
        [IO.File]::WriteAllText($file, $changed, $utf8); Assert-Refused $c[0] $c[3]
    }
    [IO.File]::WriteAllBytes($file, [byte[]](0xEF, 0xBB, 0xBF) + $good); Assert-Refused 'a byte order mark' 'byte order mark'
    Write-Signed $text 2 1; Assert-Refused 'signed with another key' 'signature with key 1 is wrong'

    # Several signatures.
    $unknown = "signature ml-dsa-65 7 $([Convert]::ToBase64String([byte[]](1..90)))`n"
    Write-Signed $text 1 1 $unknown; Assert-Good 'an unknown signature beside a good one'
    Write-Signed $text 1 1 ($unknown * 3); Assert-Good 'four signatures'
    Write-Signed $text 1 1 ($unknown * 4); Assert-Refused 'five signatures' 'more than four'
    Write-Signed $text 2; Assert-Good 'the second key'

    # Signed, but the text is not right.
    foreach ($c in @(
            @('a name twice', '"patch": "1.3.0"', '"patch": "1.2.0", "patch": "1.3.0"', "'patch' is there twice"), @('an unknown name', '"format": 1', '"format": 1, "url": "x"', "'url' is not known"),
            @('another product', 'XiaomiCameraViewerPatch', 'Other', 'product is not valid'), @('another format', '"format": 1', '"format": 2', 'format is not 1'), @('a missing field', '"patch": "1.3.0",', '', "'patch' is missing"),
            @('two numbers', '"1.3.0"', '"1.3"', 'patch is not valid'), @('a zero in front', '"1.3.0"', '"1.03.0"', 'patch is not valid'), @('three numbers for the app', '"1.5.3.2"', '"1.5.3"', 'viewer is not valid'),
            @('no size', '"size": 200', '"size": 0', 'size is not valid'), @('a large size', '"size": 200', '"size": 16777217', 'size is not valid'), @('a size as text', '"size": 200', '"size": "200"', 'size is not valid'),
            @('nothing in direct', '"module":', '"direct": {}, "module":', "'from' is missing"), @('more in direct', '"module":', "`"direct`": { `"from`": `"1.2.0`", `"size`": 5, `"exe`": `"$sha`", `"x`": 1 }, `"module`":", "'x' is not known"),
            @('direct from the same patch', '"module":', "`"direct`": { `"from`": `"1.3.0`", `"size`": 5, `"exe`": `"$sha`" }, `"module`":", 'not an earlier patch'), @('no size in direct', '"module":', "`"direct`": { `"from`": `"1.2.0`", `"size`": 0, `"exe`": `"$sha`" }, `"module`":", 'size of the module is not valid'),
            @('small letters', $sha, $sha.ToLowerInvariant(), 'sha256 is not valid'), @('a short hash', "`"$sha", "`"$($sha.Substring(1))", 'sha256 is not valid'), @('not JSON', '"viewers"', 'viewers', 'invalid'))) {
        $changed = $text.Replace($c[1], $c[2]); Assert-That ($changed -cne $text) "$($c[0]): nothing was changed"
        Write-Signed $changed; Assert-Refused $c[0] $c[3]
    }
    $date = [regex]::Match($text, '\d{4}-\d\d-\d\dT[\d:]+Z').Value
    foreach ($c in @(@('a month 13', '2026-13-01T00:00:00Z', 'DateTime'), @('no seconds', '2026-12-01T00:00Z', 'date is not valid'), @('tomorrow and later', [DateTime]::UtcNow.AddDays(2).ToString("yyyy-MM-dd'T'HH:mm:ss'Z'", [Globalization.CultureInfo]::InvariantCulture), 'in the future'))) { Write-Signed $text.Replace($date, $c[1]); Assert-Refused $c[0] $c[2] }
    $one = [regex]::Match($text, '\{\s*"viewer":[\s\S]*?\}').Value
    Write-Signed $text.Replace($one, "$one, $one"); Assert-Refused 'two entries for one version' 'two entries'
    Write-Signed ($text + ' ' * 65536); Assert-Refused 'more than 64 KB' 'larger than 64 KB'
    foreach ($c in @(@(1000, ''), @(1001, 'notes tr is not valid'))) {
        Write-Signed $text.Replace("`"module`": `"$sha`"", "`"module`": `"$sha`", `"notes`": { `"en`": `"a`", `"tr`": `"$('x' * $c[0])`", `"zh`": `"c`" }")
        if ($c[1]) { Assert-Refused "notes with $($c[0]) letters" $c[1] } else { Assert-Good "notes with $($c[0]) letters" }
    }
    Write-Signed $text.Replace("`"module`": `"$sha`"", "`"module`": `"$sha`", `"terms`": { `"en`": `"$sha`", `"tr`": `"$sha`" }"); Assert-Refused 'terms in two languages' "'zh' is missing"

    # Without -File and -Keys: updates.txt in the main folder, and the keys of every Viewer version.
    $repo = "$dir\repo"; $null = New-Item -ItemType Directory "$repo\tools", "$repo\viewer-1.0.0.0\src\settings", "$repo\viewer-2.0.0.0\src\settings"
    Copy-Item $tool "$repo\tools"; [IO.File]::WriteAllBytes("$repo\updates.txt", $good)
    $default = { param([hashtable]$with) try { & "$repo\tools\Write-UpdateInfo.ps1" @with 3>$null 6>$null | Out-Null } catch { return $_.Exception.Message } }
    Assert-That ((& $default @{ Check = $true }) -like '*no file with public keys*') 'no keys anywhere'
    Copy-Item $keys "$repo\viewer-1.0.0.0\src\settings"
    Assert-That (-not (& $default @{ Check = $true })) 'the keys are found'
    Set-Item function:Read-Host { 'y' }
    Assert-That (-not (& $default @{ Sign = "$dir\2.pem"; Password = $password }) -and [IO.File]::ReadAllText("$repo\updates.txt") -match '\Asignature ecdsa-p256-sha256 1 .+\nsignature ecdsa-p256-sha256 2 .+\n\n') 'a second signature beside the first'
    $other = Get-Content $keys -Raw | ConvertFrom-Json; $other.keys = @($other.keys[1]); $other.keys[0].number = 5
    $other | ConvertTo-Json -Depth 5 | Set-Content "$repo\viewer-2.0.0.0\src\settings\update.json"
    Assert-That ((& $default @{ Check = $true }) -like '*no signature with a key of*viewer-2.0.0.0*') 'every Viewer version needs a signature that it knows'

    # A key inside of the repository, only where Git ignores it.
    & git init -q $repo; Add-Content "$repo\.git\info\exclude" 'kept/'; $null = New-Item -ItemType Directory "$repo\kept"
    Assert-That ((& $default @{ NewKey = "$repo\tools\7.pem"; Number = 7; Password = $password; Keys = "$dir\seven.json" }) -like '*must not be in the repository*' -and -not (Test-Path "$repo\tools\7.pem")) 'a key that Git would take'
    Assert-That (-not (& $default @{ NewKey = "$repo\kept\7.pem"; Number = 7; Password = $password; Keys = "$dir\seven.json" }) -and (Test-Path "$repo\kept\7.pem")) 'a key in an ignored folder'

    # A key that nobody knows.
    & $tool -NewKey "$dir\9.pem" -Number 9 -Keys "$dir\other.json" -Password $password 6>$null
    [IO.File]::WriteAllBytes($file, $good)
    Assert-That ((Invoke-Tool @{ Sign = "$dir\9.pem"; Password = $password }) -like '*not in the files with the keys*') 'signed with an unknown key'
    Assert-That (-not (Compare-Object $good ([IO.File]::ReadAllBytes($file)) -SyncWindow 0)) 'the signed file is as before'

    # A release as a ZIP: the module and the terms come from it. The other entries stay, and the signature goes.
    [IO.File]::WriteAllBytes($file, $good)
    $zip = [IO.Compression.ZipFile]::Open("$dir\release.zip", 'Create'); $in = [ordered]@{ 'dist/libmiss.rec' = 'module'; 'TERMS.md' = 'en'; 'TERMS.tr.md' = 'tr'; 'TERMS.zh.md' = 'zh' }
    foreach ($n in $in.Keys) { $s = $zip.CreateEntry($n).Open(); $s.Write($utf8.GetBytes($in[$n])); $s.Dispose() }; $zip.Dispose()
    $new = [string][char]0x65B0
    [IO.File]::WriteAllText("$dir\notes.json", ('{ "en": "New", "tr": "Yeni\n\u001b[2K\u202e.  x\u2028.", "zh": "' + $new + '" }'), $utf8)
    Assert-That (-not (Invoke-Tool @{ Viewer = '1.10.0.0'; Patch = '1.0.0'; Package = "$dir\release.zip"; Notes = "$dir\notes.json" })) 'a second entry'
    Assert-Refused 'changed after signing' 'is not signed'
    $all = ([IO.File]::ReadAllText($file).TrimStart() | ConvertFrom-Json).viewers; $hash = { [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($utf8.GetBytes($args[0]))) }
    Assert-That ($all.Count -eq 2 -and $all[0].viewer -eq '1.5.3.2' -and $all[0].sha256 -ceq $sha -and $all[1].viewer -eq '1.10.0.0') 'both entries, in order'
    Assert-That ($all[1].sha256 -ceq (Get-FileHash "$dir\release.zip").Hash -and $all[1].module -ceq (& $hash 'module') -and $all[1].terms.en -ceq (& $hash 'en') -and $all[1].terms.tr -ceq (& $hash 'tr') -and $all[1].terms.zh -ceq (& $hash 'zh') -and $all[1].notes.zh -ceq $new) 'the values from the ZIP'
    # Before it is signed, all of it is shown, also what the window of the app would say.
    Set-Item function:Read-Host { 'n' }
    $shown = & { try { & $tool -File $file -Keys $keys -Sign "$dir\2.pem" -Password $password } catch { $null = $_ } } 6>&1 | Out-String
    Assert-That ($shown.Contains('Yeni\u000A\u001B[2K\u202E. \u0020x\u2028.') -and $shown -notmatch "[`e\u202E]") 'text that could hide other text on the console'
    foreach ($x in 'New', 'Yeni', $new, (& $hash 'en'), (& $hash 'tr'), (& $hash 'zh')) { Assert-That ($shown.Contains($x)) "'$x' is not shown before signing" }
    Assert-That (-not (Invoke-Tool @{ Sign = "$dir\2.pem"; Password = $password })) 'signed with the second key'; Assert-Good 'two entries'
    # Somebody without a key has changed the other entry. It is not taken over to be signed with the new one.
    $two = [IO.File]::ReadAllText($file); $bad = $two.Replace($sha, 'F' * 64); Assert-That ($bad -cne $two) 'the other entry is changed'
    [IO.File]::WriteAllText($file, $bad, $utf8)
    foreach ($w in @{ Patch = '1.0.1'; Package = "$dir\release.zip" }, @{ Remove = $true }) { Assert-That ((Invoke-Tool (@{ Viewer = '1.10.0.0' } + $w)) -like '*signature with key 2 is wrong*' -and [IO.File]::ReadAllText($file) -ceq $bad) 'another entry that was changed' }
    [IO.File]::WriteAllText($file, $two.Replace('sha256 2 ', 'sha256 7 '), $utf8); Assert-That ((Invoke-Tool @{ Viewer = '1.10.0.0'; Remove = $true }) -like '*no signature with a known key*') 'signed with an unknown key only'
    [IO.File]::WriteAllText($file, $two.Substring($two.IndexOf("`n`n") + 1), $utf8); Set-Item function:Read-Host { 'y' }
    $said = & $tool -File $file -Keys $keys -Viewer '1.10.0.0' -Patch '1.0.1' -Package "$dir\release.zip" 3>&1 6>$null | Out-String
    Assert-That ($said -like '*not signed*1.5.3.2*') "the entries of an unsigned file: '$said'"
    [IO.File]::WriteAllText($file, $two, $utf8)
    foreach ($v in '1.10.0.0', '1.5.3.2') { Assert-That (-not (Invoke-Tool @{ Viewer = $v; Remove = $true })) "$v removed" }
    Assert-That (-not (Invoke-Tool @{ Sign = "$dir\1.pem"; Password = $password })) 'signed without entries'; Assert-Good 'no entries'
    $zip = [IO.Compression.ZipFile]::Open("$dir\empty.zip", 'Create'); $null = $zip.CreateEntry('README.md'); $zip.Dispose()
    Assert-That ((Invoke-Tool @{ Viewer = '1.5.3.2'; Patch = '1.4.0'; Package = "$dir\empty.zip" }) -like '*no dist/libmiss.rec*') 'a ZIP without the module'

    # Only the module changes: the tags have to say so, for every release in between.
    $scripts = "$repo\viewer-1.0.0.0\scripts"; $null = New-Item -ItemType Directory $scripts; $exe = @(('A' * 64), ('B' * 64))
    function Add-Release([string]$patch, [string]$hash, [string]$list = '[]', [string]$copy = 'Copy-Checked $mod $rec $modHash') {
        [IO.File]::WriteAllText("$scripts\Build-Patch.ps1", "`$expected = '$('C' * 64)'`n`$patched  = '$hash'   # patched`n"); [IO.File]::WriteAllText("$scripts\camera-profiles.json", $list); [IO.File]::WriteAllText("$scripts\Install-Patch.ps1", "try {`n    $copy`n}`n# $patch")
        & git -C $repo add viewer-1.0.0.0/scripts; & git -C $repo -c user.name=t -c user.email=t@example.com -c commit.gpgsign=false -c core.hooksPath= commit -q -m $patch; & git -C $repo tag "viewer-1.0.0.0-v$patch"
    }
    function Write-Package([string]$patch) {
        $n = [int[]]$patch.Split('.'); $m = [byte[]]([byte[]](1..40) + [byte[]](0xBD, 0x04, 0xEF, 0xFE, 0, 0, 1, 0) + [BitConverter]::GetBytes([uint32]($n[0] * 65536 + $n[1])) + [BitConverter]::GetBytes([uint32]($n[2] * 65536))); [IO.File]::WriteAllBytes("$dir\$patch.rec", $m)
        $z = [IO.Compression.ZipFile]::Open("$dir\$patch.zip", 'Create'); foreach ($e in 'dist/libmiss.rec', 'TERMS.md', 'TERMS.tr.md', 'TERMS.zh.md') { $s = $z.CreateEntry($e).Open(); $s.Write($m); $s.Dispose() }; $z.Dispose()
    }
    $write = { param([string]$patch, [hashtable]$more) & $default (@{ Viewer = '1.0.0.0'; Patch = $patch; Package = "$dir\$patch.zip"; Module = "$dir\$patch.rec" } + $more) }
    $direct = { ([IO.File]::ReadAllText("$repo\updates.txt").TrimStart() | ConvertFrom-Json).viewers[0].direct }
    foreach ($p in '1.4.0', '1.5.0', '1.10.0', '1.11.0', '1.12.0', '1.13.0') { Write-Package $p }
    Add-Release '1.4.0' $exe[0]; Add-Release '1.5.0' $exe[0]; Add-Release '1.10.0' $exe[0]
    [IO.File]::WriteAllText("$repo\updates.txt", "`n$text")
    $e = & $write '1.10.0' @{ From = '1.4.0' }; $d = & $direct
    Assert-That (-not $e -and $d.from -ceq '1.4.0' -and $d.size -eq 56 -and $d.exe -ceq $exe[0]) "only the module: '$e'"
    Assert-That (-not (& $write '1.10.0' @{}) -and -not (& $direct)) 'not without -From'
    Assert-That ((& $write '1.10.0' @{ From = '1.3.0' }) -like '*no tag viewer-1.0.0.0-v1.3.0*') 'from a patch without a tag'
    Assert-That ((& $write '1.10.0' @{ From = '1.10.0' }) -like '*not an earlier patch*') 'from the same patch'
    Assert-That ((& $default @{ Viewer = '1.0.0.0'; Patch = '1.10.0'; Package = "$dir\1.10.0.zip"; Module = "$dir\1.5.0.rec"; From = '1.4.0' }) -like '*says that it is patch 1.5.0*') 'the module of another patch'
    $m = [IO.File]::ReadAllBytes("$dir\1.10.0.rec"); $m[0] = 9; [IO.File]::WriteAllBytes("$dir\other.rec", $m)
    Assert-That ((& $default @{ Viewer = '1.0.0.0'; Patch = '1.10.0'; Package = "$dir\1.10.0.zip"; Module = "$dir\other.rec"; From = '1.4.0' }) -like '*not the one in the ZIP*') 'another file beside the ZIP'
    Assert-That ((& $default @{ Viewer = '1.0.0.0'; Patch = '1.10.0'; Package = "$dir\1.10.0.zip"; From = '1.4.0' }) -like '*with -Module*') '-From without the module'
    # A camera list that was changed and changed back, another EXE, one more file.
    Add-Release '1.11.0' $exe[0] '[1]'; Add-Release '1.12.0' $exe[0]
    Assert-That ((& $write '1.12.0' @{ From = '1.10.0' }) -like '*Patch 1.11.0 installs more*') 'changed in between'
    Add-Release '1.13.0' $exe[1]
    Assert-That ((& $write '1.13.0' @{ From = '1.12.0' }) -like '*Patch 1.13.0 installs more*') 'another EXE'
    Write-Package '1.14.0'; Add-Release '1.14.0' $exe[1] '[]' 'Copy-Checked $mod $rec $modHash; Copy-Checked $x $y $z'
    Assert-That ((& $write '1.14.0' @{ From = '1.13.0' }) -like '*Patch 1.14.0 installs more*') 'one more file'
} finally { Remove-Item $dir -Recurse -Force }
Write-Host "$($script:checks) checks, $($script:failed) failed"
exit [int]($script:failed -gt 0)
