# Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
# Builds and runs the native unit tests (host architecture).
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$vc = 'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvarsall.bat'
$out = "$root\build\tests"
New-Item -ItemType Directory -Force $out | Out-Null
$hostArch = if ($env:PROCESSOR_ARCHITECTURE -eq 'ARM64') { 'arm64' } else { 'amd64' }
$src = "..\..\tests\unit_tests.cpp ..\..\src\common\zip.cpp ..\..\src\common\xml.cpp ..\..\src\common\util.cpp"
$sheet = "$root\src\sheet\formula.cpp"
$def = ''
if (Test-Path $sheet) { $src += " ..\..\src\sheet\formula.cpp ..\..\tests\sheet_tests.cpp"; $def = '/DQCSD_WITH_SHEET' }
if (Test-Path "$root\src\common\cfb.cpp") { $src += " ..\..\src\common\cfb.cpp ..\..\src\sheet\xlsbin.cpp ..\..\tests\legacy_tests.cpp"; $def += ' /DQCSD_WITH_LEGACY' }
$src += " ..\..\src\pdf\pdfdoc.cpp ..\..\tests\pdf_tests.cpp"; $def += ' /DQCSD_WITH_PDF'
if (Test-Path "$root\tests\writer_tests.cpp") { $src += " ..\..\src\writer\docx.cpp ..\..\src\writer\rtf.cpp ..\..\src\writer\spell.cpp ..\..\src\common\gfx.cpp ..\..\src\common\printui.cpp ..\..\src\common\theme.cpp ..\..\tests\writer_tests.cpp"; $def += ' /DQCSD_WITH_WRITER' }
$libs = ''
if (Test-Path "$root\tests\slides_tests.cpp") { $src += $(if ($src -notmatch "gfx\.cpp") { " ..\..\src\common\gfx.cpp ..\..\src\common\printui.cpp ..\..\src\common\theme.cpp" } else { "" }) + " ..\..\src\slides\pptx.cpp ..\..\src\slides\render.cpp ..\..\tests\slides_tests.cpp"; $def += ' /DQCSD_WITH_SLIDES'; $libs = ' gdiplus.lib ole32.lib winspool.lib msimg32.lib' }
$src += " ..\..\src\pdf\pdftext.cpp ..\..\src\pdf\pdfcrypt.cpp"
cmd /c "`"$vc`" $hostArch >nul && cd /d `"$out`" && cl /nologo /std:c++20 /utf-8 /EHsc /O2 /DUNICODE /D_UNICODE /DNOMINMAX $def $src user32.lib gdi32.lib comdlg32.lib advapi32.lib shell32.lib$libs /Fe:unit_tests.exe >build.log || (type build.log & exit /b 1)"
if ($LASTEXITCODE -ne 0) { throw 'unit test build failed' }
& "$out\unit_tests.exe"
exit $LASTEXITCODE
