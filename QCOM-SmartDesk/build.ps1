# Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
#
# Builds QCOM-SmartDesk.exe for Windows ARM64, ARM64EC and x64 with MSVC (Visual Studio 2022).
#   .\build.ps1                     # all three architectures, Release
#   .\build.ps1 -Arch arm64         # one architecture (arm64 | arm64ec | x64)
#   .\build.ps1 -Debug              # debug build
#   .\build.ps1 -Installer          # also build the Inno Setup installers
# Output: build\<arch>\QCOM-SmartDesk.exe  (and dist\ for installers)
param(
  [ValidateSet('all', 'arm64', 'arm64ec', 'x64')][string]$Arch = 'all',
  [switch]$Debug,
  [switch]$Installer
)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = $null
if (Test-Path $vswhere) { $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.ARM64 -property installationPath }
if (-not $vs) { $vs = 'C:\Program Files\Microsoft Visual Studio\2022\Community' }
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvarsall.bat'
if (-not (Test-Path $vcvars)) { throw "vcvarsall.bat not found under $vs" }

$hostArch = if ($env:PROCESSOR_ARCHITECTURE -eq 'ARM64') { 'arm64' } else { 'amd64' }
function VcvarsTarget($a) {
  switch ($a) {
    'x64'     { if ($hostArch -eq 'arm64') { 'arm64_amd64' } else { 'amd64' } }
    'arm64'   { if ($hostArch -eq 'arm64') { 'arm64' } else { 'amd64_arm64' } }
    'arm64ec' { if ($hostArch -eq 'arm64') { 'arm64' } else { 'amd64_arm64' } }
  }
}

# Icons are generated once (needs Python + Pillow); committed .ico files are reused otherwise.
if (-not (Test-Path "$root\res\app.ico")) { python "$root\tools\make_icons.py" }

$sources = Get-ChildItem -Recurse "$root\src" -Filter *.cpp | ForEach-Object { "`"$($_.FullName)`"" }
$libs = 'user32.lib gdi32.lib comdlg32.lib comctl32.lib shell32.lib ole32.lib oleaut32.lib uuid.lib advapi32.lib gdiplus.lib winspool.lib shlwapi.lib windowsapp.lib msimg32.lib'
$archs = if ($Arch -eq 'all') { @('arm64', 'arm64ec', 'x64') } else { @($Arch) }

foreach ($a in $archs) {
  $out = if ($Debug) { "$root\build\$a-debug" } else { "$root\build\$a" }
  $obj = "$out\obj"
  if (Test-Path $obj) { Remove-Item -Recurse -Force $obj }
  New-Item -ItemType Directory -Force $obj | Out-Null
  $opt = if ($Debug) { '/Od /Zi /MTd /D_DEBUG' } else { '/O2 /Oi /GL /MT /DNDEBUG /Zi' }
  $ltcg = if ($Debug) { '' } else { '/LTCG /OPT:REF /OPT:ICF' }
  $ecFlag = if ($a -eq 'arm64ec') { '/arm64EC' } else { '' }
  $machine = switch ($a) { 'x64' { 'X64' } 'arm64' { 'ARM64' } 'arm64ec' { 'ARM64EC' } }
  $cl = "cl /nologo /c $ecFlag /std:c++20 /utf-8 /EHsc /W3 /permissive- /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS $opt /Fo`"$obj\\`" /Fd`"$obj\vc.pdb`" $($sources -join ' ')"
  $rc = "rc /nologo /fo `"$obj\QCOM-SmartDesk.res`" `"$root\res\QCOM-SmartDesk.rc`""
  $link = "link /nologo /MACHINE:$machine /SUBSYSTEM:WINDOWS /DEBUG /PDB:`"$out\QCOM-SmartDesk.pdb`" /PDBALTPATH:%%_PDB%% $ltcg /MANIFEST:EMBED /OUT:`"$out\QCOM-SmartDesk.exe`" `"$obj\*.obj`" `"$obj\QCOM-SmartDesk.res`" $libs"
  Write-Host "=== Building $a ===" -ForegroundColor Cyan
  $bat = "$obj\build.cmd"
  Set-Content -Encoding ASCII $bat "@echo off`r`ncall `"$vcvars`" $(VcvarsTarget $a) >nul || exit /b 1`r`ncd /d `"$root\res`"`r`n$cl || exit /b 2`r`n$rc || exit /b 3`r`n$link || exit /b 4`r`n"
  cmd /c "`"$bat`""
  if ($LASTEXITCODE -ne 0) { throw "Build failed for $a (step $LASTEXITCODE)" }
  Copy-Item "$root\LICENSE" "$out\LICENSE.txt" -Force
  Write-Host "OK -> $out\QCOM-SmartDesk.exe" -ForegroundColor Green
}

if ($Installer) {
  $iscc = @("$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe", "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe") | Where-Object { Test-Path $_ } | Select-Object -First 1
  if (-not $iscc) { throw 'Inno Setup 6 (ISCC.exe) not found.' }
  foreach ($a in $archs) {
    & $iscc /Q "/DArch=$a" "$root\installer\QCOM-SmartDesk.iss"
    if ($LASTEXITCODE -ne 0) { throw "Installer failed for $a" }
  }
  Get-ChildItem "$root\dist\*.exe" | ForEach-Object { "{0}  {1}" -f (Get-FileHash $_ -Algorithm SHA256).Hash, $_.Name } | Set-Content "$root\dist\SHA256SUMS.txt"
}
