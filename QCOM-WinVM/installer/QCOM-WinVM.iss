; Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
; SPDX-License-Identifier: BSD-3-Clause
;
; One installer per architecture. Installs the self-contained single-file build.
; Build: ISCC.exe /DArch=arm64 installer\QCOM-WinVM.iss
;        ISCC.exe /DArch=x64   installer\QCOM-WinVM.iss

#ifndef Arch
  #error Pass /DArch=arm64 or /DArch=x64
#endif

#define MyAppName "QCOM-WinVM"
#define MyAppVersion "1.0.0"
#define MyAppExe "QCOM-WinVM.exe"

[Setup]
AppId={{12FC7548-7615-4C19-A5FD-FF01BF0CD298}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher=Qualcomm Innovation Center, Inc.
VersionInfoVersion={#MyAppVersion}
VersionInfoDescription=QCOM-WinVM Setup
UninstallDisplayName={#MyAppName}
CloseApplications=yes
AppCopyright=Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
DefaultDirName={autopf}\QCOM-WinVM
DefaultGroupName={#MyAppName}
UninstallDisplayIcon={app}\{#MyAppExe}
SetupIconFile=..\src\QCOM-WinVM.App\Assets\QCOM-WinVM.ico
LicenseFile=..\LICENSE
OutputDir=..\dist
OutputBaseFilename=QCOM-WinVM-Setup-{#MyAppVersion}-win-{#Arch}
#if Arch == "arm64"
ArchitecturesAllowed=arm64
ArchitecturesInstallIn64BitMode=arm64
#else
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
#endif
MinVersion=10.0.22000
PrivilegesRequired=admin
Compression=lzma2
SolidCompression=yes
WizardStyle=modern

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
; Simplified Chinese is an unofficial Inno Setup translation; it is used only when the file is present.
#if FileExists(CompilerPath + "Languages\ChineseSimplified.isl")
Name: "chinesesimplified"; MessagesFile: "compiler:Languages\ChineseSimplified.isl"
#endif

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "..\dist\QCOM-WinVM-{#MyAppVersion}-win-{#Arch}-standalone\{#MyAppExe}"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\LICENSE"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExe}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExe}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#MyAppExe}"; Description: "{cm:LaunchProgram,{#MyAppName}}"; Flags: nowait postinstall skipifsilent
