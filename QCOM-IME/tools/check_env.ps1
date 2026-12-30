# Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause

# Checks that the tools needed to build QCOM-IME are installed. Does not install anything.
# Usage: powershell -ExecutionPolicy Bypass -File tools\check_env.ps1
$ok = $true
function Report($name, $good, $detail) {
    $mark = if ($good) { '[ OK ]' } else { '[MISS]' }
    Write-Host ("{0} {1}  {2}" -f $mark, $name.PadRight(34), $detail)
    if (-not $good) { $script:ok = $false }
}

# Visual Studio 2022 with the three MSVC toolsets
$vs = 'C:\Program Files\Microsoft Visual Studio\2022\Community'
$vcvars = "$vs\VC\Auxiliary\Build\vcvarsall.bat"
Report 'Visual Studio 2022 (vcvarsall.bat)' (Test-Path $vcvars) $vcvars
$msvc = Get-ChildItem "$vs\VC\Tools\MSVC" -Directory -ErrorAction SilentlyContinue | Sort-Object Name | Select-Object -Last 1
if ($msvc) {
    foreach ($h in 'Hostarm64', 'Hostx64') {
        foreach ($t in 'x86', 'x64', 'arm64') {
            $cl = Join-Path $msvc.FullName "bin\$h\$t\cl.exe"
            if (Test-Path $cl) { Report "MSVC cl.exe  host=$h target=$t" $true $msvc.Name }
        }
    }
    foreach ($t in 'x86', 'x64', 'arm64') {
        $lib = Join-Path $msvc.FullName "lib\$t\libcmt.lib"
        Report "static CRT (libcmt.lib) $t" (Test-Path $lib) ''
    }
    Report 'ARM64EC libs' (Test-Path (Join-Path $msvc.FullName 'lib\arm64ec')) ''
} else { Report 'MSVC toolset' $false "$vs\VC\Tools\MSVC" }

# Windows SDK
$inc = 'C:\Program Files (x86)\Windows Kits\10\Include'
$sdk = Get-ChildItem $inc -Directory -ErrorAction SilentlyContinue | Where-Object { $_.Name -like '10.*' } | Sort-Object Name | Select-Object -Last 1
Report 'Windows SDK' ($null -ne $sdk) ($(if ($sdk) { $sdk.Name } else { $inc }))
if ($sdk) {
    Report 'msctf.h (TSF headers)' (Test-Path "$($sdk.FullName)\um\msctf.h") ''
    foreach ($t in 'x86', 'x64', 'arm64') {
        Report "SDK uuid.lib $t" (Test-Path "C:\Program Files (x86)\Windows Kits\10\Lib\$($sdk.Name)\um\$t\uuid.lib") ''
    }
}

# Windows cabinet tool used to pack the payload
Report 'makecab.exe' ($null -ne (Get-Command makecab -ErrorAction SilentlyContinue)) ''

# Python (dictionary generation only; standard library)
$py = Get-Command python -ErrorAction SilentlyContinue
Report 'Python (dictionary generation)' ($null -ne $py) ($(if ($py) { (& python --version 2>&1) } else { 'optional: data\*.txt are already included' }))

# Third-party tables
$tables = 'rime-ice\8105.dict.yaml', 'rime-ice\base.dict.yaml', 'rime-ice\ext.dict.yaml', 'rime-wubi\wubi86.dict.yaml', 'yanhuacuo-98wubi-tables\wubi98.txt'
$root = Split-Path $PSScriptRoot
foreach ($t in $tables) { Report "third_party\$t" (Test-Path "$root\third_party\$t") '' }

if ($ok) { Write-Host "`nEnvironment OK." } else { Write-Host "`nSome items are missing (see [MISS])."; exit 1 }
