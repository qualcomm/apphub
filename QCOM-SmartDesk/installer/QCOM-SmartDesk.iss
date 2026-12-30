; Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
; SPDX-License-Identifier: BSD-3-Clause
;
; Build:  ISCC.exe /DArch=arm64 QCOM-SmartDesk.iss    (arm64 | arm64ec | x64)
; Input:  ..\build\<arch>\QCOM-SmartDesk.exe   (output of build.ps1)
; Output: ..\dist\QCOM-SmartDesk-Setup-<version>-win-<arch>.exe

#ifndef Arch
  #define Arch "x64"
#endif
#ifndef AppVersion
  #define AppVersion "1.0.0"
#endif
#define AppName "QCOM-SmartDesk"
#define AppExe "QCOM-SmartDesk.exe"

[Setup]
AppId={{D62993FE-DBBA-4332-AB45-F09AFECBC55B}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion} ({#Arch})
AppPublisher=Qualcomm Innovation Center, Inc.
AppCopyright=Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
VersionInfoVersion={#AppVersion}.0
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
UninstallDisplayIcon={app}\{#AppExe}
UninstallDisplayName={#AppName}
LicenseFile=..\LICENSE
OutputDir=..\dist
OutputBaseFilename=QCOM-SmartDesk-Setup-{#AppVersion}-win-{#Arch}
SetupIconFile=..\res\app.ico
Compression=lzma2/ultra
SolidCompression=yes
WizardStyle=modern
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ChangesAssociations=yes
CloseApplications=yes
DisableProgramGroupPage=yes
#if Arch == "x64"
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
#else
ArchitecturesAllowed=arm64
ArchitecturesInstallIn64BitMode=arm64
#endif

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "chinesesimplified"; MessagesFile: "ChineseSimplified.isl"

[CustomMessages]
english.AssocTask=Offer QCOM-SmartDesk in "Open with" for .docx, .xlsx, .pptx, .pdf, .rtf and .csv files
chinesesimplified.AssocTask=在 .docx、.xlsx、.pptx、.pdf、.rtf、.csv 文件的“打开方式”中提供 QCOM-SmartDesk
english.Writer=QCOM-SmartDesk Writer
chinesesimplified.Writer=QCOM-SmartDesk 文字
english.Sheet=QCOM-SmartDesk Sheet
chinesesimplified.Sheet=QCOM-SmartDesk 表格
english.Slides=QCOM-SmartDesk Slides
chinesesimplified.Slides=QCOM-SmartDesk 演示
english.LaunchApp=Launch QCOM-SmartDesk
chinesesimplified.LaunchApp=运行 QCOM-SmartDesk

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
Name: "assoc"; Description: "{cm:AssocTask}"; GroupDescription: "{cm:AdditionalIcons}"

[Files]
Source: "..\build\{#Arch}\QCOM-SmartDesk.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "..\THIRD_PARTY_NOTICES.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\README.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\README.zh-CN.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\docs\USAGE.md"; DestDir: "{app}\docs"; Flags: ignoreversion
Source: "..\docs\USAGE.zh-CN.md"; DestDir: "{app}\docs"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\{#AppName}\{#AppName}"; Filename: "{app}\{#AppExe}"
Name: "{autoprograms}\{#AppName}\{cm:Writer}"; Filename: "{app}\{#AppExe}"; Parameters: "--writer"; IconIndex: 1
Name: "{autoprograms}\{#AppName}\{cm:Sheet}"; Filename: "{app}\{#AppExe}"; Parameters: "--sheet"; IconIndex: 2
Name: "{autoprograms}\{#AppName}\{cm:Slides}"; Filename: "{app}\{#AppExe}"; Parameters: "--slides"; IconIndex: 3
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppExe}"; Tasks: desktopicon

[Registry]
; ProgIDs (per user or per machine depending on install mode). Defaults are not taken over:
; QCOM-SmartDesk is only added to "Open with"; the user chooses it in Windows Settings > Default apps.
Root: HKA; Subkey: "Software\Classes\QCOMSmartDesk.Document"; ValueType: string; ValueData: "QCOM-SmartDesk Document"; Flags: uninsdeletekey; Tasks: assoc
Root: HKA; Subkey: "Software\Classes\QCOMSmartDesk.Document\DefaultIcon"; ValueType: string; ValueData: "{app}\{#AppExe},1"; Tasks: assoc
Root: HKA; Subkey: "Software\Classes\QCOMSmartDesk.Document\shell\open\command"; ValueType: string; ValueData: """{app}\{#AppExe}"" ""%1"""; Tasks: assoc
Root: HKA; Subkey: "Software\Classes\QCOMSmartDesk.Workbook"; ValueType: string; ValueData: "QCOM-SmartDesk Workbook"; Flags: uninsdeletekey; Tasks: assoc
Root: HKA; Subkey: "Software\Classes\QCOMSmartDesk.Workbook\DefaultIcon"; ValueType: string; ValueData: "{app}\{#AppExe},2"; Tasks: assoc
Root: HKA; Subkey: "Software\Classes\QCOMSmartDesk.Workbook\shell\open\command"; ValueType: string; ValueData: """{app}\{#AppExe}"" ""%1"""; Tasks: assoc
Root: HKA; Subkey: "Software\Classes\QCOMSmartDesk.Presentation"; ValueType: string; ValueData: "QCOM-SmartDesk Presentation"; Flags: uninsdeletekey; Tasks: assoc
Root: HKA; Subkey: "Software\Classes\QCOMSmartDesk.Presentation\DefaultIcon"; ValueType: string; ValueData: "{app}\{#AppExe},3"; Tasks: assoc
Root: HKA; Subkey: "Software\Classes\QCOMSmartDesk.Presentation\shell\open\command"; ValueType: string; ValueData: """{app}\{#AppExe}"" ""%1"""; Tasks: assoc
Root: HKA; Subkey: "Software\Classes\QCOMSmartDesk.Pdf"; ValueType: string; ValueData: "QCOM-SmartDesk PDF"; Flags: uninsdeletekey; Tasks: assoc
Root: HKA; Subkey: "Software\Classes\QCOMSmartDesk.Pdf\DefaultIcon"; ValueType: string; ValueData: "{app}\{#AppExe},4"; Tasks: assoc
Root: HKA; Subkey: "Software\Classes\QCOMSmartDesk.Pdf\shell\open\command"; ValueType: string; ValueData: """{app}\{#AppExe}"" ""%1"""; Tasks: assoc
Root: HKA; Subkey: "Software\Classes\.docx\OpenWithProgids"; ValueType: string; ValueName: "QCOMSmartDesk.Document"; ValueData: ""; Flags: uninsdeletevalue; Tasks: assoc
Root: HKA; Subkey: "Software\Classes\.rtf\OpenWithProgids"; ValueType: string; ValueName: "QCOMSmartDesk.Document"; ValueData: ""; Flags: uninsdeletevalue; Tasks: assoc
Root: HKA; Subkey: "Software\Classes\.xlsx\OpenWithProgids"; ValueType: string; ValueName: "QCOMSmartDesk.Workbook"; ValueData: ""; Flags: uninsdeletevalue; Tasks: assoc
Root: HKA; Subkey: "Software\Classes\.csv\OpenWithProgids"; ValueType: string; ValueName: "QCOMSmartDesk.Workbook"; ValueData: ""; Flags: uninsdeletevalue; Tasks: assoc
Root: HKA; Subkey: "Software\Classes\.pptx\OpenWithProgids"; ValueType: string; ValueName: "QCOMSmartDesk.Presentation"; ValueData: ""; Flags: uninsdeletevalue; Tasks: assoc
Root: HKA; Subkey: "Software\Classes\.pdf\OpenWithProgids"; ValueType: string; ValueName: "QCOMSmartDesk.Pdf"; ValueData: ""; Flags: uninsdeletevalue; Tasks: assoc
Root: HKCU; Subkey: "Software\QCOM-SmartDesk"; Flags: uninsdeletekey

[Run]
Filename: "{app}\{#AppExe}"; Description: "{cm:LaunchApp}"; Flags: nowait postinstall skipifsilent
