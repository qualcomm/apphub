# QCOM-WinVM

English | [简体中文](README.zh-CN.md)

A desktop virtual machine manager for **Windows on Arm (ARM64) and x64 PCs**, built on Windows Hyper-V. It runs Windows 11 virtual machines of the same architecture as your PC.

See the [user guide](docs/USAGE.md) to get started.

## Features

- Create Windows 11 VMs with a wizard (UEFI, Secure Boot, virtual TPM 2.0)
- Power control, console and snapshots
- VM settings, export, import and delete
- Virtual switch manager
- English and Simplified Chinese UI, light and dark themes

## Settings and data

Preferences live in `%LOCALAPPDATA%\QCOM-WinVM\settings.json` (language, refresh interval, auto-console / auto-boot options, confirmation prompts, window layout) and logs in `%LOCALAPPDATA%\QCOM-WinVM\logs`. Uninstalling does not touch your VMs; delete that folder to reset the app.

## Requirements

- Windows 11 Pro, Enterprise or Education with Hyper-V enabled
- Membership of the **Hyper-V Administrators** group (the app can add you)

## Installers

Download the installers from the [QCOM-WinVM 1.0.0 release](https://github.com/qualcomm/apphub/releases/tag/QCOM-WinVM-v1.0.0).

| File | For which PC |
|---|---|
| `QCOM-WinVM-Setup-1.0.0-win-arm64.exe` | **Windows on Arm (ARM64) PCs**, for example Snapdragon X series laptops. Runs Windows 11 Arm64 virtual machines. |
| `QCOM-WinVM-Setup-1.0.0-win-x64.exe` | **x64 PCs** with an Intel or AMD processor. Runs Windows 11 x64 virtual machines. |

Both include the .NET runtime. To see which one you need, check **Settings → System → About → System type**. The installers are not code-signed, so Windows SmartScreen may show a warning.

## Where to download the Windows ISO

Use the official Microsoft download page. Do not use third-party mirrors.

| Guest | Official source |
|---|---|
| **Windows 11 on Arm (ARM64)** — for ARM64 hosts | [microsoft.com/software-download/windows11arm64](https://www.microsoft.com/software-download/windows11arm64) |
| **Windows 11 (x64)** — for x64 hosts | [microsoft.com/software-download/windows11](https://www.microsoft.com/software-download/windows11) |

Steps on the ARM64 page: choose the Windows 11 Arm64 ISO, pick your language, and download the `.iso`.
Microsoft changes this page from time to time, so if the layout differs, search for "Windows 11 Arm64 ISO download" on microsoft.com.
Subscribers can also get ISOs from Visual Studio / MSDN subscriptions or their organization's volume-licensing portal.

Notes:
- Keep the architecture in the file name (for example `Win11_25H2_English_Arm64.iso` or `Win11_25H2_English_x64.iso`). The new-VM wizard auto-detects ISOs in your **Downloads**, **Desktop** and **Documents** folders and pre-fills the newest one whose name states your host architecture (Arm64 or x64).
- A downloaded ISO installs and runs without a product key, but with limitations until activated. Activation and licensing follow Microsoft's terms; this project does not provide keys.

## Quick start

1. Install and start QCOM-WinVM. Fix the permission banner if one appears.
2. File → New virtual machine, pick the ISO. Suggested: 4 vCPU, 8 GB memory, 64 GB or more disk, keep TPM, use the Default Switch.
3. When the console shows *Press any key to boot from CD or DVD*, press a key right away. If you miss it, click Reset.
4. After setup finishes, eject the ISO in Settings, or use VM → Boot from hard disk.

## Build from source

Requires the .NET 9 SDK.

```bash
dotnet build QCOM-WinVM.sln -c Release "-p:Platform=Any CPU"
dotnet publish src/QCOM-WinVM.App/QCOM-WinVM.App.csproj -p:PublishProfile=SingleFile "-p:Platform=Any CPU"
dotnet publish src/QCOM-WinVM.App/QCOM-WinVM.App.csproj -p:PublishProfile=SingleFile "-p:Platform=Any CPU" -r win-x64 -o dist/QCOM-WinVM-1.0.0-win-x64-standalone
```

Then build the installers with [Inno Setup 6](https://jrsoftware.org/isinfo.php): `ISCC.exe /DArch=arm64 installer\QCOM-WinVM.iss` and `ISCC.exe /DArch=x64 installer\QCOM-WinVM.iss`.

## Architecture

```
src/QCOM-WinVM.Core      UI-independent core library
  Ps.cs               .NET value -> PowerShell literal (single-quote escaping, including curly quotes)
  HyperVScripts.cs    Generates every Hyper-V script (pure functions)
  PowerShellRunner.cs Starts powershell.exe with -EncodedCommand, UTF-8 output, parses ##JSON## marker lines and CLIXML errors
  HyperVService.cs    Async API + JSON deserialization + friendly error messages
  NewVmSpec.cs        New-VM parameters and validation (Windows 11 minimums)
  IsoLocator.cs       Finds already-downloaded ISOs, prefers Arm64
  Loc*.cs             UI localization (English / Simplified Chinese string tables)
  AppSettings.cs      Per-user preferences (JSON); AppLog.cs rolling file log
src/QCOM-WinVM.App       WPF UI (MainWindow / NewVmWindow / SwitchesWindow / NewSwitchWindow / OptionsWindow / AboutWindow / InputDialog)
```

Every operation starts one PowerShell process, and loading the Hyper-V module takes about a second. A persistent runspace or direct WMI calls (`root\virtualization\v2`) could make the UI faster later.

## Known limitations

- The console opens in a separate window.
- No multiple disks or network adapters, USB passthrough or shared folders.

## License

Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.  
SPDX-License-Identifier: BSD-3-Clause. See [LICENSE](LICENSE).
