# QCOM-WinVM 使用文档

[English](USAGE.md) | 简体中文 · [项目介绍](../README.zh-CN.md)

## 1. 安装

1. 需要 Windows 11 专业版、企业版或教育版，并在 BIOS/UEFI 中打开虚拟化。
2. 用管理员身份打开 PowerShell，启用 Hyper-V，然后重启：
   ```powershell
   Enable-WindowsOptionalFeature -Online -FeatureName Microsoft-Hyper-V-All
   ```
3. ARM64 电脑运行 `QCOM-WinVM-Setup-1.0.0-win-arm64.exe`，x64 电脑运行 `QCOM-WinVM-Setup-1.0.0-win-x64.exe`。
4. 如果出现权限提示条，点“**加入 Hyper-V Administrators 组(推荐)**”，然后注销并重新登录。

## 2. 获取 Windows ISO

从微软官网下载与电脑架构一致的 ISO：[Arm64](https://www.microsoft.com/software-download/windows11arm64) 或 [x64](https://www.microsoft.com/software-download/windows11)。
文件名保留 `Arm64` 或 `x64`，并放在**下载**、**桌面**或**文档**文件夹，程序可以自动找到。

## 3. 新建虚拟机并安装系统

1. 选择 **文件 → 新建虚拟机...**(Ctrl+N)，确认 ISO。建议 4 个 vCPU、8 GB 内存、64 GB 硬盘、**Default Switch**，保留 TPM。
2. 出现 *Press any key to boot from CD or DVD* 时立即按键。错过了就用 **虚拟机 → 重启并从安装光盘引导**。
3. 系统装好后，在“设置”页点“**弹出**”。

## 4. 日常使用

| 操作 | 方法 |
|---|---|
| 打开控制台 | 双击虚拟机(Ctrl+O) |
| 开机、关机、挂起、暂停、重置 | **虚拟机** 菜单或工具栏。“强制关闭电源”可能丢失数据 |
| 快照 | “快照”页：拍摄、恢复、重命名、删除 |
| 修改 CPU、内存、ISO | “设置”页，改完点“**应用**”。改 CPU 和内存需先关机 |
| 备份或复制虚拟机 | **导出...**，再用 **文件 → 导入虚拟机...** |
| 删除虚拟机 | **删除...**。删掉的硬盘无法恢复 |
| 管理虚拟交换机 | **文件 → 虚拟交换机管理器**(Ctrl+Shift+S) |
| 语言和主题 | **文件 → 选项**(Ctrl+,) |

## 5. 常见问题

| 问题 | 处理 |
|---|---|
| 客户机没有网络 | 使用 **Default Switch**；仍不通时用 **虚拟机 → 配置虚拟机网络(静态 IP)** |
| 找不到 ISO 或无法引导 | 确认与电脑架构一致(Arm64 或 x64)，或点“**浏览...**”手动选择 |
| 其他问题 | 运行 **帮助 → 环境检查**；反馈时附上 **帮助 → 复制诊断信息** |

---

Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.  
SPDX-License-Identifier: BSD-3-Clause。详见 [LICENSE](../LICENSE)。
