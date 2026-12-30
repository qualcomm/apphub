# QCOM-WinVM User Guide

English | [简体中文](USAGE.zh-CN.md) · [Project overview](../README.md)

## 1. Install

1. You need Windows 11 Pro, Enterprise or Education with virtualization enabled in BIOS/UEFI.
2. Enable Hyper-V in an administrator PowerShell, then reboot:
   ```powershell
   Enable-WindowsOptionalFeature -Online -FeatureName Microsoft-Hyper-V-All
   ```
3. Run `QCOM-WinVM-Setup-1.0.0-win-arm64.exe` (ARM64 PC) or `QCOM-WinVM-Setup-1.0.0-win-x64.exe` (x64 PC).
4. If a permission banner appears, click **Add me to Hyper-V Administrators (recommended)**, then sign out and back in.

## 2. Get a Windows ISO

Download the ISO that matches your PC from Microsoft: [Arm64](https://www.microsoft.com/software-download/windows11arm64) or [x64](https://www.microsoft.com/software-download/windows11).
Keep `Arm64` or `x64` in the file name and save it to **Downloads**, **Desktop** or **Documents** so the app can find it.

## 3. Create a VM and install Windows

1. Choose **File → New virtual machine...** (Ctrl+N) and check the ISO. Suggested: 4 vCPU, 8 GB memory, 64 GB disk, **Default Switch**, TPM enabled.
2. When *Press any key to boot from CD or DVD* appears, press a key right away. If you miss it, use **VM → Reboot from install disc**.
3. After Windows is installed, click **Eject** on the Settings tab.

## 4. Daily use

| Task | How |
|---|---|
| Open the console | Double-click the VM (Ctrl+O) |
| Start, shut down, suspend, pause, reset | **VM** menu or toolbar. **Force power off** may lose data |
| Snapshots | Snapshots tab: take, restore, rename, delete |
| Change CPU, memory, ISO | Settings tab, then **Apply**. CPU and memory need the VM off |
| Back up or copy a VM | **Export...**, then **File → Import virtual machine...** |
| Delete a VM | **Delete...**. Deleted disks cannot be recovered |
| Manage virtual switches | **File → Virtual switch manager** (Ctrl+Shift+S) |
| Language and theme | **File → Options** (Ctrl+,) |

## 5. Troubleshooting

| Problem | Solution |
|---|---|
| Guest has no network | Use **Default Switch**. If it still fails, use **VM → Configure VM network (static IP)** |
| ISO not found or does not boot | Check that it matches your PC (Arm64 or x64), or pick it with **Browse...** |
| Anything else | Run **Help → Environment check**. When reporting a problem, attach **Help → Copy diagnostics** |

---

Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.  
SPDX-License-Identifier: BSD-3-Clause. See [LICENSE](../LICENSE).
