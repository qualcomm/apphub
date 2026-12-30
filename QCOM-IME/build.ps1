# Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause

# Builds QCOM-IME.dll for x86, x64, arm64 into out\<arch>\
$vs = 'C:\Program Files\Microsoft Visual Studio\2022\Community'
$vcvars = "$vs\VC\Auxiliary\Build\vcvarsall.bat"
$root = $PSScriptRoot
$hostArch = if ($env:PROCESSOR_ARCHITECTURE -eq 'ARM64') { 'arm64' } else { 'amd64' }
$targets = @{ x86 = "${hostArch}_x86"; x64 = "${hostArch}_amd64"; arm64 = $(if ($hostArch -eq "arm64") {"arm64"} else {"amd64_arm64"}) }
foreach ($a in 'x86','x64','arm64') {
  $o = "$root\out\$a"; New-Item -ItemType Directory -Force $o | Out-Null
  $cmd = "`"$vcvars`" $($targets[$a]) >nul && cl /nologo /O2 /EHsc /MT /std:c++17 /utf-8 /DUNICODE /D_UNICODE /LD `"$root\src\qcom-ime.cpp`" /Fo`"$o\\`" /Fe`"$o\QCOM-IME.dll`" /link /DEF:`"$root\src\qcom-ime.def`" ole32.lib oleaut32.lib user32.lib gdi32.lib shlwapi.lib advapi32.lib uuid.lib"
  Write-Host "=== $a"
  cmd /c $cmd
  Copy-Item "$root\data\dict.txt" "$o\dict.txt" -Force
}

