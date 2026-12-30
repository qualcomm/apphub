# Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause

# Run in an elevated PowerShell:  .\install.ps1   (or  .\install.ps1 -Uninstall)
param([switch]$Uninstall)
if (-not ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole('Administrator')) {
  Write-Error 'Please run from an elevated (Administrator) PowerShell.'; exit 1
}
$dst = "$env:ProgramFiles\QCOM-IME"
$isArm = $env:PROCESSOR_ARCHITECTURE -eq 'ARM64' -or $env:PROCESSOR_ARCHITEW6432 -eq 'ARM64'
$nativeDir = if ($isArm) { 'arm64x' } else { 'x64' }   # arm64x serves native ARM64 + emulated x64 processes
$reg64 = "$env:windir\System32\regsvr32.exe"
$reg32 = "$env:windir\SysWOW64\regsvr32.exe"
if ($Uninstall) {
  & $reg64 /u /s "$dst\$nativeDir\QCOM-IME.dll"
  & $reg32 /u /s "$dst\x86\QCOM-IME.dll"
  Write-Host 'Unregistered. Files remain in' $dst; exit 0
}
foreach ($a in $nativeDir, 'x86') {
  New-Item -ItemType Directory -Force "$dst\$a" | Out-Null
  Copy-Item "$PSScriptRoot\out\$a\QCOM-IME.dll", "$PSScriptRoot\out\$a\dict.txt" "$dst\$a" -Force
}
& $reg64 /s "$dst\$nativeDir\QCOM-IME.dll"; "native/x64 regsvr32 exit: $LASTEXITCODE"
& $reg32 /s "$dst\x86\QCOM-IME.dll";        "x86 regsvr32 exit: $LASTEXITCODE"
Write-Host 'Done. Add "QCOM输入法" under Settings > Time & language > Language & region > Chinese (Simplified) > Keyboards, then sign out/in.'

