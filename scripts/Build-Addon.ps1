<#
.SYNOPSIS
    Builds the add-on module libmiss.rec (32-bit).
.DESCRIPTION
    Needs Visual Studio 2017 or later with the C++ tools, and the files of
    Qt 5.12.10 for MSVC 2017 32-bit (package "qtbase"). Only the headers and import
    libraries of Qt are used; at run time the module uses the Qt files of the app.
.PARAMETER QtDir
    The folder that contains the bin, include and lib folders of Qt.
.PARAMETER OutDir
    Where libmiss.rec is written. Default: the folder dist of the repository.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$QtDir,
    [string]$OutDir
)
$ErrorActionPreference = 'Stop'
if (-not $OutDir) { $OutDir = Join-Path (Split-Path $PSScriptRoot) 'dist' }     # $PSScriptRoot is empty above in Windows PowerShell
$src = Join-Path (Split-Path $PSScriptRoot) 'src'
if (-not (Test-Path "$QtDir\include\QtWidgets")) { throw "Qt was not found in $QtDir." }

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'Visual Studio with the C++ tools was not found.' }

$obj = Join-Path ([IO.Path]::GetTempPath()) "libmiss-build-$PID"
New-Item -ItemType Directory -Force $obj, $OutDir | Out-Null
$OutDir = (Resolve-Path $OutDir).Path
$QtDir = (Resolve-Path $QtDir).Path
try {
    # The options stand in files, so that paths with spaces need no extra care.
    $inc = '', '\QtCore', '\QtGui', '\QtWidgets' | ForEach-Object { "/I`"$QtDir\include$_`"" }
    $common = '/nologo /c /W3 /O2 /MD /GS /DUNICODE /D_UNICODE /DNDEBUG /Fo.\'
    $files = @{
        'c.rsp'    = "$common `"$src\download.c`" `"$src\forward.c`""
        'cpp.rsp'  = "$common /MP /EHsc /utf-8 /DQT_NO_DEBUG /D_SILENCE_STDEXT_ARR_ITERS_DEPRECATION_WARNING $inc `"$src\text.cpp`" `"$src\library.cpp`" `"$src\joined.cpp`" `"$src\imported.cpp`" `"$src\mp4.cpp`" `"$src\connect.cpp`" `"$src\all_cameras.cpp`" `"$src\models.cpp`" `"$src\cloud.cpp`" `"$src\camera_settings.cpp`" `"$src\settings_window.cpp`" `"$src\frame.cpp`" `"$src\downloads.cpp`" `"$src\open_file.cpp`" `"$src\video.cpp`" `"$src\preview.cpp`" `"$src\layout.cpp`" `"$src\layout_editor.cpp`" `"$src\view.cpp`" `"$src\titlebar.cpp`" `"$src\window.cpp`""
        'link.rsp' = "/nologo /DLL /MACHINE:X86 /DYNAMICBASE /NXCOMPAT /SAFESEH /OPT:REF /OPT:ICF /Brepro /DEF:`"$src\forward.def`" /IMPLIB:out.lib " +
                     "/OUT:`"$OutDir\libmiss.rec`" download.obj forward.obj text.obj library.obj joined.obj imported.obj mp4.obj connect.obj all_cameras.obj models.obj cloud.obj camera_settings.obj settings_window.obj frame.obj downloads.obj open_file.obj video.obj preview.obj layout.obj layout_editor.obj view.obj titlebar.obj window.obj libmiss.res real.lib " +
                     "`"$QtDir\lib\Qt5Core.lib`" `"$QtDir\lib\Qt5Gui.lib`" `"$QtDir\lib\Qt5Widgets.lib`" ole32.lib oleaut32.lib user32.lib shell32.lib uuid.lib"
        'build.cmd' = @"
@echo off
chcp 65001 >nul
call "$vs\VC\Auxiliary\Build\vcvarsamd64_x86.bat" >nul 2>nul || exit /b 1
lib /nologo /MACHINE:X86 /DEF:"$src\libmiss.def" /OUT:real.lib || exit /b 1
rc /nologo /fo libmiss.res "$src\libmiss.rc" || exit /b 1
cl @c.rsp || exit /b 1
cl @cpp.rsp || exit /b 1
link @link.rsp || exit /b 1
"@
    }
    # The compiler reads UTF-16 with a mark, the command prompt UTF-8 without one.
    foreach ($f in $files.Keys) { [IO.File]::WriteAllText("$obj\$f", $files[$f], $(if ($f -like '*.rsp') { [Text.Encoding]::Unicode } else { New-Object Text.UTF8Encoding $false })) }
    Push-Location $obj
    try { & cmd.exe /c '.\build.cmd'; if ($LASTEXITCODE) { throw 'The build failed.' } } finally { Pop-Location }
}
finally { Remove-Item $obj -Recurse -Force -ErrorAction SilentlyContinue }
$out = Get-Item "$OutDir\libmiss.rec"
Write-Host "$($out.FullName), $($out.Length) bytes, SHA-256 $((Get-FileHash $out).Hash)"
