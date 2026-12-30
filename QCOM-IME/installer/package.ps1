# Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause

# Build the DLLs and the installers.
#   package.ps1                 all three:  QCOM-IME_Setup_arm64.exe, QCOM-IME_Setup_x64.exe, QCOM-IME_Setup.exe (universal)
#   package.ps1 -Target arm64   only the Windows Arm64 installer (arm64x + x86 DLLs)
#   package.ps1 -Target x64     only the Windows x64 installer   (x64 + x86 DLLs)
#   package.ps1 -Target universal  one installer for both (picks the DLL at install time)
param([ValidateSet('all', 'arm64', 'x64', 'universal')][string]$Target = 'all')
$ErrorActionPreference='Stop'
$root = Split-Path $PSScriptRoot
$vcvars = 'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvarsall.bat'
# dictionaries: regenerate from third_party when Python is available (otherwise use data\*.txt as they are)
if (Get-Command python -ErrorAction SilentlyContinue) { python "$root\tools\build_dicts.py"; if ($LASTEXITCODE) { throw 'build_dicts failed' } }
& "$root\build.ps1"
# ARM64X hybrid
$o="$root\out\arm64x"; New-Item -ItemType Directory -Force $o | Out-Null
$libs='ole32.lib oleaut32.lib user32.lib gdi32.lib shlwapi.lib advapi32.lib uuid.lib'
cmd /c "`"$vcvars`" arm64 >nul && cd /d `"$root`" && cl /nologo /c /O2 /EHsc /MT /std:c++17 /utf-8 /DUNICODE /D_UNICODE /arm64EC src\qcom-ime.cpp /Fo$o\ec.obj && cl /nologo /c /O2 /EHsc /MT /std:c++17 /utf-8 /DUNICODE /D_UNICODE src\qcom-ime.cpp /Fo$o\a64.obj && link /nologo /DLL /MACHINE:ARM64X /OUT:$o\QCOM-IME.dll /DEF:src\qcom-ime.def $o\ec.obj /defarm64native:src\qcom-ime.def $o\a64.obj $libs"
if ($LASTEXITCODE) { throw 'arm64x failed' }
# ---- one installer = one CAB payload + one setup stub (x86 exe, runs on x64 and Arm64 Windows)
$out = "$root\dist"; New-Item -ItemType Directory -Force $out | Out-Null
function New-Installer([string]$Name, [string[]]$Dlls, [string]$Define) {
    Write-Host "=== installer: $Name  (DLLs: $($Dlls -join ', '))"
    $st = "$PSScriptRoot\stage"; Remove-Item $st -Recurse -Force -ErrorAction SilentlyContinue; New-Item -ItemType Directory $st | Out-Null
    foreach ($a in $Dlls) { Copy-Item "$root\out\$a\QCOM-IME.dll" "$st\${a}_QCOM-IME.dll" }
    Copy-Item "$root\data\dict.txt", "$root\data\assoc.txt", "$root\data\wubi.txt", "$root\data\wubi98.txt" $st
    # license texts (installed to <install dir>\licenses)
    Copy-Item "$root\third_party\rime-ice\LICENSE" "$st\LICENSE-rime-ice.txt"
    Copy-Item "$root\third_party\rime-wubi\LICENSE" "$st\LICENSE-rime-wubi.txt"
    Copy-Item "$root\third_party\yanhuacuo-98wubi-tables\LICENSE" "$st\LICENSE-98wubi-tables.txt"
    Copy-Item "$root\THIRD_PARTY.md" "$st\THIRD_PARTY.txt"
    Copy-Item "$root\LICENSE" "$st\LICENSE-QCOM-IME.txt"
    $ddf = "$PSScriptRoot\payload.ddf"
    $lines = @('.OPTION EXPLICIT', '.Set CabinetNameTemplate=payload.cab', '.Set DiskDirectoryTemplate=.', '.Set Cabinet=on', '.Set Compress=on', '.Set CompressionType=LZX', '.Set CompressionMemory=21', '.Set MaxDiskSize=0')
    Get-ChildItem $st | % { $lines += "`"$($_.FullName)`" `"$($_.Name)`"" }
    Set-Content $ddf $lines -Encoding ascii
    Remove-Item "$PSScriptRoot\payload.cab" -ErrorAction SilentlyContinue
    Push-Location $PSScriptRoot; makecab /F payload.ddf | Out-Null; Pop-Location
    if (-not (Test-Path "$PSScriptRoot\payload.cab")) { throw 'makecab failed' }
    Remove-Item "$out\$Name" -Force -ErrorAction SilentlyContinue
    cmd /c "`"$vcvars`" arm64_x86 >nul && cd /d `"$PSScriptRoot`" && rc /nologo setup.rc && cl /nologo /O2 /EHsc /MT /std:c++17 /utf-8 /DUNICODE /D_UNICODE $Define setup.cpp setup.res /Fe`"$out\$Name`" /link /SUBSYSTEM:WINDOWS gdi32.lib gdiplus.lib shlwapi.lib advapi32.lib user32.lib shell32.lib ole32.lib"
    if ($LASTEXITCODE) { throw "setup build failed: $Name" }
}
if ($Target -in 'all', 'arm64')     { New-Installer 'QCOM-IME_Setup_arm64.exe' @('x86', 'arm64x') '/DQCOM_IME_TARGET_ARM64' }
if ($Target -in 'all', 'x64')       { New-Installer 'QCOM-IME_Setup_x64.exe'   @('x86', 'x64')    '/DQCOM_IME_TARGET_X64' }
if ($Target -in 'all', 'universal') { New-Installer 'QCOM-IME_Setup.exe'       @('x86', 'x64', 'arm64x') '' }
Get-ChildItem "$out\QCOM-IME_Setup*.exe" | Select-Object Name, Length
