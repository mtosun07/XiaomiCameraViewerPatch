#Requires -Version 7
<#
.SYNOPSIS
    Builds the add-on module and its tests, and runs them without a camera or the app.
.PARAMETER QtDir
    See scripts\Build-Addon.ps1.
.PARAMETER WorkDir
    A folder for the build and the results. It is emptied first.
.PARAMETER Toolset
    See scripts\Build-Addon.ps1. Only for the module.
.PARAMETER WindowsSdk
    The same.
#>
param([Parameter(Mandatory)][string]$QtDir, [string]$WorkDir = (Join-Path ([IO.Path]::GetTempPath()) 'libmiss-tests'), [string]$Toolset, [string]$WindowsSdk)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$QtDir = (Resolve-Path $QtDir).Path
if (Test-Path $WorkDir) { Remove-Item $WorkDir -Recurse -Force }
$WorkDir = (New-Item -ItemType Directory $WorkDir).FullName
foreach ($d in 'core', 'mp4', 'library', 'connect', 'view', 'app', 'cameras', 'settings', 'panel', 'untested', 'compare', 'video', 'renew', 'net', 'update', 'update_window') { New-Item -ItemType Directory "$WorkDir\$d", "$WorkDir\$d-files" | Out-Null }

& "$PSScriptRoot\check-texts.ps1"
& "$PSScriptRoot\check-source.ps1"
& "$root\scripts\Build-Addon.ps1" -QtDir $QtDir -OutDir "$WorkDir\app" -Toolset $Toolset -WindowsSdk $WindowsSdk | Out-Host
Copy-Item "$WorkDir\app\libmiss.rec" "$WorkDir\cameras"

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$inc = '', '\QtCore', '\QtGui', '\QtWidgets' | ForEach-Object { "/I`"$QtDir\include$_`"" }
$qt = "/nologo /MP /W3 /O2 /MD /EHsc /utf-8 /DUNICODE /DQT_NO_DEBUG /D_SILENCE_STDEXT_ARR_ITERS_DEPRECATION_WARNING /D_CRT_SECURE_NO_WARNINGS $inc"
$cmd = {
    param($name, $body)
    Set-Content "$WorkDir\$name\b.cmd" "@echo off`r`ncall `"$vs\VC\Auxiliary\Build\vcvarsamd64_x86.bat`" >nul 2>nul`r`n$body" -Encoding Default
}
Set-Content "$WorkDir\core\a.rsp" "/nologo /W4 /O2 /MT /DT_NO_REPLY=250 /DT_IDLE=150 /DT_RETRY=100 /DT_SPACE=200 /DT_LATE=400 /DT_FILE=1500 /DT_CHECKED=150 /DDL_TEST `"$root\src\download.c`" `"$root\tests\download_test.c`" /Fe:test.exe"
& $cmd 'core' 'cl @a.rsp || exit /b 1'
Set-Content "$WorkDir\mp4\a.rsp" "$qt `"$root\src\mp4.cpp`" `"$root\tests\mp4_test.cpp`" /Fe:test.exe `"$QtDir\lib\Qt5Core.lib`""
& $cmd 'mp4' 'cl @a.rsp || exit /b 1'
Set-Content "$WorkDir\library\a.rsp" "$qt `"$root\src\library.cpp`" `"$root\src\joined.cpp`" `"$root\src\imported.cpp`" `"$root\src\mp4.cpp`" `"$root\tests\library_test.cpp`" /Fe:test.exe `"$QtDir\lib\Qt5Core.lib`""
& $cmd 'library' 'cl @a.rsp || exit /b 1'
Set-Content "$WorkDir\connect\a.rsp" "$qt `"$root\src\library.cpp`" `"$root\src\joined.cpp`" `"$root\src\imported.cpp`" `"$root\src\mp4.cpp`" `"$root\src\connect.cpp`" `"$root\src\all_cameras.cpp`" `"$root\src\titlebar.cpp`" `"$root\tests\connect_test.cpp`" /Fe:test.exe `"$QtDir\lib\Qt5Core.lib`" `"$QtDir\lib\Qt5Gui.lib`" `"$QtDir\lib\Qt5Widgets.lib`" user32.lib"
& $cmd 'connect' 'cl @a.rsp || exit /b 1'
Set-Content "$WorkDir\view\a.rsp" "$qt `"$root\src\layout.cpp`" `"$root\src\layout_editor.cpp`" `"$root\src\view.cpp`" `"$root\src\titlebar.cpp`" `"$root\src\frame.cpp`" `"$root\tests\view_test.cpp`" /Fe:test.exe `"$QtDir\lib\Qt5Core.lib`" `"$QtDir\lib\Qt5Gui.lib`" `"$QtDir\lib\Qt5Widgets.lib`" user32.lib /link /FIXED:NO"
& $cmd 'view' 'cl @a.rsp || exit /b 1'
Set-Content "$WorkDir\settings\a.rsp" "$qt `"$root\src\library.cpp`" `"$root\src\joined.cpp`" `"$root\src\imported.cpp`" `"$root\src\mp4.cpp`" `"$root\src\connect.cpp`" `"$root\src\models.cpp`" `"$root\src\corrections.cpp`" `"$root\src\cloud.cpp`" `"$root\src\camera_settings.cpp`" `"$root\tests\settings_test.cpp`" /Fe:test.exe `"$QtDir\lib\Qt5Core.lib`" `"$QtDir\lib\Qt5Gui.lib`" `"$QtDir\lib\Qt5Widgets.lib`" user32.lib /link /FIXED:NO"
& $cmd 'settings' "copy /y `"$root\src\settings\*.json`" . >nul || exit /b 1`r`ncopy /y `"$root\scripts\camera-profiles.json`" . >nul || exit /b 1`r`ncl @a.rsp || exit /b 1"
Set-Content "$WorkDir\panel\a.rsp" "$qt /DLOOK_MS=100 `"$root\src\library.cpp`" `"$root\src\joined.cpp`" `"$root\src\imported.cpp`" `"$root\src\mp4.cpp`" `"$root\src\connect.cpp`" `"$root\src\models.cpp`" `"$root\src\corrections.cpp`" `"$root\src\cloud.cpp`" `"$root\src\camera_settings.cpp`" `"$root\src\text.cpp`" `"$root\src\compare.cpp`" `"$root\src\compare_window.cpp`" `"$root\src\report.cpp`" `"$root\src\settings_window.cpp`" `"$root\tests\settings_window_test.cpp`" libmiss.res /Fe:test.exe `"$QtDir\lib\Qt5Core.lib`" `"$QtDir\lib\Qt5Gui.lib`" `"$QtDir\lib\Qt5Widgets.lib`" user32.lib /link /FIXED:NO"
& $cmd 'panel' "copy /y `"$root\src\settings\*.json`" . >nul || exit /b 1`r`nrc /nologo /fo libmiss.res `"$root\src\libmiss.rc`" || exit /b 1`r`ncl @a.rsp || exit /b 1"
Set-Content "$WorkDir\untested\a.rsp" "$qt /DLOOK_MS=100 /DUNTESTED `"$root\src\library.cpp`" `"$root\src\joined.cpp`" `"$root\src\imported.cpp`" `"$root\src\mp4.cpp`" `"$root\src\connect.cpp`" `"$root\src\models.cpp`" `"$root\src\corrections.cpp`" `"$root\src\cloud.cpp`" `"$root\src\camera_settings.cpp`" `"$root\src\text.cpp`" `"$root\src\compare.cpp`" `"$root\src\compare_window.cpp`" `"$root\src\report.cpp`" `"$root\src\settings_window.cpp`" `"$root\tests\settings_window_test.cpp`" libmiss.res /Fe:test.exe `"$QtDir\lib\Qt5Core.lib`" `"$QtDir\lib\Qt5Gui.lib`" `"$QtDir\lib\Qt5Widgets.lib`" user32.lib /link /FIXED:NO"
& $cmd 'untested' "copy /y `"$root\src\settings\*.json`" . >nul || exit /b 1`r`nrc /nologo /fo libmiss.res `"$root\src\libmiss.rc`" || exit /b 1`r`ncl @a.rsp || exit /b 1"
# A small program: the fake cloud has to be behind its code, at the addresses of the app.
Set-Content "$WorkDir\compare\a.rsp" "$($qt.Replace('/O2', '/O1')) /DLOOK_MS=100 /DSTABLE_MS=40 /DLATE_MS=400 /DSETTLE_MS=3000 `"$root\src\library.cpp`" `"$root\src\joined.cpp`" `"$root\src\imported.cpp`" `"$root\src\mp4.cpp`" `"$root\src\connect.cpp`" `"$root\src\models.cpp`" `"$root\src\corrections.cpp`" `"$root\src\cloud.cpp`" `"$root\src\camera_settings.cpp`" `"$root\src\text.cpp`" `"$root\src\compare.cpp`" `"$root\src\compare_window.cpp`" `"$root\src\report.cpp`" `"$root\src\settings_window.cpp`" `"$root\tests\compare_test.cpp`" libmiss.res /Fe:test.exe `"$QtDir\lib\Qt5Core.lib`" `"$QtDir\lib\Qt5Gui.lib`" `"$QtDir\lib\Qt5Widgets.lib`" user32.lib /link /FIXED:NO"
& $cmd 'compare' "copy /y `"$root\src\settings\*.json`" . >nul || exit /b 1`r`nrc /nologo /fo libmiss.res `"$root\src\libmiss.rc`" || exit /b 1`r`ncl @a.rsp || exit /b 1"
# One stand-in under the five names of the FFmpeg libraries.
Set-Content "$WorkDir\video\f.rsp" "/nologo /W3 /O2 /MD /LD `"$root\tests\fake_ffmpeg.c`" /Fe:avformat-58.dll"
Set-Content "$WorkDir\video\a.rsp" "$qt `"$root\src\video.cpp`" `"$root\src\preview.cpp`" `"$root\tests\video_test.cpp`" /Fe:test.exe `"$QtDir\lib\Qt5Core.lib`" `"$QtDir\lib\Qt5Gui.lib`" `"$QtDir\lib\Qt5Widgets.lib`""
& $cmd 'video' "cl @f.rsp || exit /b 1`r`nfor %%n in (avcodec-58 avutil-56 swresample-3 swscale-5) do copy /y avformat-58.dll %%n.dll >nul || exit /b 1`r`ncopy /y `"$root\src\lang\*.json`" . >nul || exit /b 1`r`ncl @a.rsp || exit /b 1"
Set-Content "$WorkDir\renew\c.rsp" "/nologo /c /W4 /O2 /MD /DUNICODE /DT_NO_REPLY=200 /DT_IDLE=150 /DT_RETRY=50 /DT_SPACE=200 /DT_LATE=300 /DT_FILE=10000 /DT_CHECKED=1000 /DT_LIST=600 `"$root\src\download.c`""
Set-Content "$WorkDir\renew\a.rsp" "$qt download.obj `"$root\src\library.cpp`" `"$root\src\joined.cpp`" `"$root\src\imported.cpp`" `"$root\src\mp4.cpp`" `"$root\src\connect.cpp`" `"$root\src\text.cpp`" `"$root\src\video.cpp`" `"$root\src\preview.cpp`" `"$root\src\open_file.cpp`" `"$root\src\downloads.cpp`" `"$root\tests\renew_test.cpp`" libmiss.res /Fe:test.exe `"$QtDir\lib\Qt5Core.lib`" `"$QtDir\lib\Qt5Gui.lib`" `"$QtDir\lib\Qt5Widgets.lib`" ole32.lib oleaut32.lib user32.lib shell32.lib uuid.lib"
& $cmd 'renew' "rc /nologo /fo libmiss.res `"$root\src\libmiss.rc`" || exit /b 1`r`ncl @c.rsp || exit /b 1`r`ncl @a.rsp || exit /b 1"
Set-Content "$WorkDir\net\a.rsp" "$qt /DNET_TEST /DNET_STEP_MS=2000 /DNET_DATA_MS=500 `"$root\src\net.cpp`" `"$root\tests\net_test.cpp`" /Fe:test.exe `"$QtDir\lib\Qt5Core.lib`" winhttp.lib ws2_32.lib"
& $cmd 'net' 'cl @a.rsp || exit /b 1'
Set-Content "$WorkDir\update\a.rsp" "$qt /DINSTALL_WAIT_MS=10 `"$root\src\library.cpp`" `"$root\src\joined.cpp`" `"$root\src\imported.cpp`" `"$root\src\mp4.cpp`" `"$root\src\text.cpp`" `"$root\src\update_info.cpp`" `"$root\src\install.cpp`" `"$root\src\updates.cpp`" `"$root\tests\update_test.cpp`" libmiss.res /Fe:test.exe `"$QtDir\lib\Qt5Core.lib`" bcrypt.lib user32.lib advapi32.lib"
& $cmd 'update' "copy /y `"$(Split-Path $root)\updates.txt`" . >nul || exit /b 1`r`nrc /nologo /fo libmiss.res `"$root\src\libmiss.rc`" || exit /b 1`r`ncl @a.rsp || exit /b 1"
Set-Content "$WorkDir\update_window\a.rsp" "$qt /DLOOK_MS=40 /DTOAST_MS=300 /DINSTALL_WAIT_MS=10 `"$root\src\library.cpp`" `"$root\src\joined.cpp`" `"$root\src\imported.cpp`" `"$root\src\mp4.cpp`" `"$root\src\text.cpp`" `"$root\src\titlebar.cpp`" `"$root\src\open_file.cpp`" `"$root\src\update_info.cpp`" `"$root\src\install.cpp`" `"$root\src\updates.cpp`" `"$root\src\update_window.cpp`" `"$root\tests\update_window_test.cpp`" libmiss.res /Fe:test.exe `"$QtDir\lib\Qt5Core.lib`" `"$QtDir\lib\Qt5Gui.lib`" `"$QtDir\lib\Qt5Widgets.lib`" ole32.lib oleaut32.lib user32.lib shell32.lib uuid.lib bcrypt.lib advapi32.lib"
& $cmd 'update_window' "rc /nologo /fo libmiss.res `"$root\src\libmiss.rc`" || exit /b 1`r`ncl @a.rsp || exit /b 1"
Set-Content "$WorkDir\app\f.rsp" "/nologo /W3 /O2 /MT /LD `"$root\tests\fake_camera.c`" /Fe:libmiss.dll /link /DEF:`"$root\tests\fake_camera.def`" /IMPLIB:fake.lib"
Set-Content "$WorkDir\app\a.rsp" "$qt `"$root\tests\app_test.cpp`" `"$root\tests\fake_shell.c`" `"$root\src\open_file.cpp`" /Fe:test.exe forward.lib ole32.lib oleaut32.lib user32.lib shell32.lib uuid.lib `"$QtDir\lib\Qt5Core.lib`" `"$QtDir\lib\Qt5Gui.lib`" `"$QtDir\lib\Qt5Widgets.lib`""
& $cmd 'app' "cl @f.rsp || exit /b 1`r`nlib /nologo /MACHINE:X86 /DEF:`"$root\src\forward.def`" /OUT:forward.lib || exit /b 1`r`ncl @a.rsp || exit /b 1"

Copy-Item "$WorkDir\app\f.rsp" "$WorkDir\cameras"
Set-Content "$WorkDir\cameras\a.rsp" "$qt `"$root\tests\all_cameras_test.cpp`" /Fe:test.exe forward.lib IMIWidgets.lib `"$QtDir\lib\Qt5Core.lib`" `"$QtDir\lib\Qt5Gui.lib`" `"$QtDir\lib\Qt5Widgets.lib`" user32.lib /link /FIXED:NO"
Set-Content "$WorkDir\cameras\w.rsp" "$qt /LD /DFAKE_WIDGETS `"$root\tests\fake_widgets.cpp`" /Fe:IMIWidgets.dll `"$QtDir\lib\Qt5Core.lib`""
& $cmd 'cameras' "cl @f.rsp || exit /b 1`r`ncl @w.rsp || exit /b 1`r`nlib /nologo /MACHINE:X86 /DEF:`"$root\src\forward.def`" /OUT:forward.lib || exit /b 1`r`ncl @a.rsp || exit /b 1"

$env:PATH = "$QtDir\bin;$env:PATH"
$env:QT_QPA_PLATFORM = 'offscreen'
$env:QT_QPA_FONTDIR = "$env:windir\Fonts"
$env:QT_QPA_PLATFORM_PLUGIN_PATH = "$QtDir\plugins\platforms"
$groups = 'core', 'mp4', 'library', 'connect', 'view', 'app', 'cameras', 'settings', 'panel', 'untested', 'compare', 'video', 'renew', 'net', 'update', 'update_window'
# The tests measure times. So none of them runs while something is compiled, and only as many at once as the computer has room for.
$cores = [Environment]::ProcessorCount
$built = @($groups | ForEach-Object -ThrottleLimit ([Math]::Max(2, $cores / 2)) -Parallel {
    Set-Location "$using:WorkDir\$_"
    $out = @(& cmd.exe /c '.\b.cmd' 2>&1)
    [pscustomobject]@{ Name = $_; Code = [int]($LASTEXITCODE -ne 0); Text = $out }
})
$run = {
    $d = "$using:WorkDir\$_"
    $p = Start-Process "$d\test.exe" "`"$d-files`"" -WorkingDirectory $d -PassThru -NoNewWindow -RedirectStandardOutput "$d\out.txt" -RedirectStandardError "$d\err.txt"
    $null = $p.Handle
    if (-not $p.WaitForExit(900000)) { $p.Kill(); $code = 'timeout' } else { $code = $p.ExitCode }
    [pscustomobject]@{ Name = $_; Code = $code; Text = @(Get-Content "$d\out.txt") + @(Get-Content "$d\err.txt") }
}
$results = @($built | Where-Object Code)
$ready = @($built | Where-Object Code -EQ 0 | ForEach-Object Name)
$alone = 'core', 'renew'                                        # their times are very short
$long = 'app', 'cameras', 'library'                             # first, so that nothing is left waiting for them at the end
$results += @(@($long | Where-Object { $_ -in $ready }) + @($ready | Where-Object { $_ -notin $long + $alone }) | ForEach-Object -ThrottleLimit ([Math]::Min(8, [Math]::Max(2, $cores - 1))) -Parallel $run)
$results += @($alone | Where-Object { $_ -in $ready } | ForEach-Object -ThrottleLimit 1 -Parallel $run)
$results | Sort-Object Name | ForEach-Object { Write-Host "[$($_.Name)] exit $($_.Code)"; $_.Text | ForEach-Object { Write-Host "  $_" } }
if ($results.Code -ne 0) { exit 1 }
