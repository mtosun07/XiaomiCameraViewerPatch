<#
.SYNOPSIS
    Builds the add-on module libmiss.rec (32-bit).
.DESCRIPTION
    Needs Visual Studio 2017 or later with the C++ tools, and the files of
    Qt 5.12.10 for MSVC 2017 32-bit (package "qtbase"). Only the headers and import
    libraries of Qt are used; at run time the module uses the Qt files of the app.
    The same source code gives the same file in every folder, if the versions of the
    compiler and of the Windows SDK are the same. The script shows them at the end.
.PARAMETER QtDir
    The folder that contains the bin, include and lib folders of Qt.
.PARAMETER OutDir
    Where libmiss.rec is written. Default: the folder dist beside this one.
.PARAMETER Toolset
    The version of the C++ tools, for example 14.44.35207. Default: the newest.
.PARAMETER WindowsSdk
    The version of the Windows SDK, for example 10.0.26100.0. Default: the newest.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$QtDir,
    [string]$OutDir,
    [ValidatePattern('^[0-9.]*$')][string]$Toolset,
    [ValidatePattern('^[0-9.]*$')][string]$WindowsSdk
)
$ErrorActionPreference = 'Stop'
if (-not $OutDir) { $OutDir = Join-Path (Split-Path $PSScriptRoot) 'dist' }     # $PSScriptRoot is empty above in Windows PowerShell
$src = Join-Path (Split-Path $PSScriptRoot) 'src'
if (-not (Test-Path "$QtDir\include\QtWidgets")) { throw "Qt was not found in $QtDir." }

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'Visual Studio with the C++ tools was not found.' }

$obj = Join-Path ([IO.Path]::GetTempPath()) "libmiss-build-$PID"
$options = "$WindowsSdk $(if ($Toolset) { "-vcvars_ver=$Toolset" })".Trim()
New-Item -ItemType Directory -Force $obj, $OutDir | Out-Null
$OutDir = (Resolve-Path $OutDir).Path
$QtDir = (Resolve-Path $QtDir).Path.TrimEnd('\')
try {
    # A copy of the source under names without a path, with the same line ends whatever Git has made of them:
    # the texts and models are part of the module as they are.
    $viewer = Split-Path $PSScriptRoot
    $repo = Split-Path $viewer
    foreach ($f in Get-ChildItem $src -Recurse -File) {
        $to = "$obj\v\src$($f.FullName.Substring($src.Length))"
        New-Item -ItemType Directory -Force (Split-Path $to) | Out-Null
        [IO.File]::WriteAllText($to, [IO.File]::ReadAllText($f.FullName).Replace("`r`n", "`n"), (New-Object Text.UTF8Encoding $false))
    }
    foreach ($t in 'TERMS.md', 'TERMS.tr.md', 'TERMS.zh.md') {
        [IO.File]::WriteAllText("$obj\v\$t", [IO.File]::ReadAllText("$viewer\$t").Replace("`r`n", "`n"), (New-Object Text.UTF8Encoding $false))
    }
    [IO.File]::WriteAllText("$obj\LICENSE", [IO.File]::ReadAllText("$repo\LICENSE").Replace("`r`n", "`n"), (New-Object Text.UTF8Encoding $false))
    # The options stand in files, so that paths with spaces need no extra care.
    $inc = '', '\QtCore', '\QtGui', '\QtWidgets' | ForEach-Object { "/I`"$QtDir\include$_`"" }
    # The folders that are left get fixed names, so that nothing in the module depends on them.
    $common = "/nologo /c /W3 /O2 /MD /GS /DUNICODE /D_UNICODE /DNDEBUG /Fo.\ /experimental:deterministic `"/pathmap:$obj=build`" `"/pathmap:$QtDir=qt`""
    $files = @{
        'c.rsp'    = "$common src\download.c src\forward.c"
        'cpp.rsp'  = "$common /MP /EHsc /utf-8 /DQT_NO_DEBUG /D_SILENCE_STDEXT_ARR_ITERS_DEPRECATION_WARNING $inc src\text.cpp src\library.cpp src\joined.cpp src\imported.cpp src\mp4.cpp src\connect.cpp src\all_cameras.cpp src\models.cpp src\corrections.cpp src\cloud.cpp src\camera_settings.cpp src\compare.cpp src\compare_window.cpp src\report.cpp src\net.cpp src\update_info.cpp src\install.cpp src\updates.cpp src\update_window.cpp src\settings_window.cpp src\frame.cpp src\downloads.cpp src\open_file.cpp src\video.cpp src\preview.cpp src\layout.cpp src\layout_editor.cpp src\view.cpp src\titlebar.cpp src\window.cpp"
        'link.rsp' = "/nologo /DLL /MACHINE:X86 /DYNAMICBASE /NXCOMPAT /SAFESEH /OPT:REF /OPT:ICF /Brepro /DEF:src\forward.def /IMPLIB:out.lib " +
                     "/OUT:`"$OutDir\libmiss.rec`" download.obj forward.obj text.obj library.obj joined.obj imported.obj mp4.obj connect.obj all_cameras.obj models.obj corrections.obj cloud.obj camera_settings.obj compare.obj compare_window.obj report.obj net.obj update_info.obj install.obj updates.obj update_window.obj settings_window.obj frame.obj downloads.obj open_file.obj video.obj preview.obj layout.obj layout_editor.obj view.obj titlebar.obj window.obj libmiss.res real.lib " +
                     "`"$QtDir\lib\Qt5Core.lib`" `"$QtDir\lib\Qt5Gui.lib`" `"$QtDir\lib\Qt5Widgets.lib`" ole32.lib oleaut32.lib user32.lib shell32.lib uuid.lib winhttp.lib bcrypt.lib advapi32.lib"
        'build.cmd' = @"
@echo off
chcp 65001 >nul
call "$vs\VC\Auxiliary\Build\vcvarsamd64_x86.bat" $options >nul 2>nul || (echo The C++ tools or the Windows SDK were not found. & exit /b 1)
where cl.exe > cl.txt || exit /b 1
echo %VCToolsVersion% %WindowsSDKVersion%> tools.txt
lib /nologo /MACHINE:X86 /DEF:src\libmiss.def /OUT:real.lib || exit /b 1
rc /nologo /fo libmiss.res src\libmiss.rc || exit /b 1
cl @c.rsp "/pathmap:%VCToolsInstallDir:~0,-1%=vc" "/pathmap:%WindowsSdkDir:~0,-1%=sdk" || exit /b 1
cl @cpp.rsp "/pathmap:%VCToolsInstallDir:~0,-1%=vc" "/pathmap:%WindowsSdkDir:~0,-1%=sdk" || exit /b 1
link @link.rsp || exit /b 1
"@
    }
    # The compiler reads UTF-16 with a mark, the command prompt UTF-8 without one.
    foreach ($f in $files.Keys) { [IO.File]::WriteAllText("$obj\v\$f", $files[$f], $(if ($f -like '*.rsp') { [Text.Encoding]::Unicode } else { New-Object Text.UTF8Encoding $false })) }
    Push-Location "$obj\v"
    try { & cmd.exe /c '.\build.cmd'; if ($LASTEXITCODE) { throw 'The build failed.' } } finally { Pop-Location }
    $cl = (Get-Item (Get-Content "$obj\v\cl.txt" -Encoding UTF8 -TotalCount 1)).VersionInfo
    $used, $sdk = (Get-Content "$obj\v\tools.txt").Trim().TrimEnd('\') -split ' '
}
finally { Remove-Item $obj -Recurse -Force -ErrorAction SilentlyContinue }
Write-Host "Compiler $($cl.FileVersionRaw), C++ tools $used, Windows SDK $sdk"
$out = Get-Item "$OutDir\libmiss.rec"
Write-Host "$($out.FullName), $($out.Length) bytes, SHA-256 $((Get-FileHash $out).Hash)"
