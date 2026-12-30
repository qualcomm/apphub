# QCOM-WinVM

[English](README.md) | 简体中文

面向 **Windows on Arm (ARM64) 和 x64 电脑** 的桌面虚拟机管理器，基于 Windows 自带的 Hyper-V，运行与电脑架构一致的 Windows 11 虚拟机。

上手请看[使用文档](docs/USAGE.zh-CN.md)。

## 功能

- 向导式新建 Windows 11 虚拟机(UEFI、安全启动、虚拟 TPM 2.0)
- 电源控制、控制台和快照
- 虚拟机设置、导出、导入和删除
- 虚拟交换机管理器
- 中英文界面，浅色和深色主题

## 设置与数据

偏好设置保存在 `%LOCALAPPDATA%\QCOM-WinVM\settings.json`(语言、刷新间隔、自动控制台/自动光盘引导、确认提示、窗口布局)，日志在 `%LOCALAPPDATA%\QCOM-WinVM\logs`。卸载不会动你的虚拟机；想重置程序，删除该文件夹即可。

## 运行要求

- Windows 11 专业版、企业版或教育版，并启用 Hyper-V
- 当前用户在 **Hyper-V Administrators** 组中(程序可以帮你加入)

## 安装包

安装包请从 [QCOM-WinVM 1.0.0 发布页](https://github.com/qualcomm/apphub/releases/tag/QCOM-WinVM-v1.0.0)下载。

| 文件 | 适用电脑 |
|---|---|
| `QCOM-WinVM-Setup-1.0.0-win-arm64.exe` | **Windows on Arm (ARM64) 电脑**，例如搭载 Snapdragon X 系列的笔记本。运行 Windows 11 Arm64 虚拟机。 |
| `QCOM-WinVM-Setup-1.0.0-win-x64.exe` | **x64 电脑**(Intel 或 AMD 处理器)。运行 Windows 11 x64 虚拟机。 |

两个安装包都已包含 .NET 运行时。不确定选哪个，查看 **设置 → 系统 → 系统信息 → 系统类型**。安装包没有代码签名，Windows SmartScreen 可能弹出警告。

## Windows ISO 在哪里下载

请用 Microsoft 官方下载页，不要用第三方镜像站。

| 客户机 | 官方来源 |
|---|---|
| **Windows 11 on Arm (ARM64)**：ARM64 主机用 | [microsoft.com/software-download/windows11arm64](https://www.microsoft.com/software-download/windows11arm64) |
| **Windows 11 (x64)**：x64 主机用 | [microsoft.com/software-download/windows11](https://www.microsoft.com/software-download/windows11) |

ARM64 页面的操作：选择 Windows 11 Arm64 ISO，选好语言，下载 `.iso` 文件。
微软会不定期调整页面，如果页面和上面描述不一样，可以在 microsoft.com 上搜索“Windows 11 Arm64 ISO 下载”。
有 Visual Studio / MSDN 订阅或企业批量授权门户的用户，也可以从那里下载 ISO。

注意：
- 文件名里请保留架构标识(例如 `Win11_25H2_English_Arm64.iso` 或 `Win11_25H2_English_x64.iso`)。新建向导会自动扫描你的**下载**、**桌面**和**文档**文件夹，自动填入文件名标明与主机架构一致(Arm64 或 x64)的最新 ISO。
- 没有产品密钥也可以安装并运行 ISO，但激活前功能有限制。激活和授权遵循 Microsoft 的条款，本项目不提供密钥。

## 快速开始

1. 安装并启动 QCOM-WinVM。如果出现权限提示条，先按提示处理。
2. 文件 → 新建虚拟机，选择 ISO。建议 4 个 vCPU、8 GB 内存、64 GB 以上硬盘，保留 TPM，网络选 Default Switch。
3. 控制台里出现 *Press any key to boot from CD or DVD* 时立即按键；错过了就点“重置”。
4. 装完后，在设置里弹出 ISO，或者用“虚拟机 → 从硬盘引导”。

## 从源码构建

需要 .NET 9 SDK。

```bash
dotnet build QCOM-WinVM.sln -c Release "-p:Platform=Any CPU"
dotnet publish src/QCOM-WinVM.App/QCOM-WinVM.App.csproj -p:PublishProfile=SingleFile "-p:Platform=Any CPU"
dotnet publish src/QCOM-WinVM.App/QCOM-WinVM.App.csproj -p:PublishProfile=SingleFile "-p:Platform=Any CPU" -r win-x64 -o dist/QCOM-WinVM-1.0.0-win-x64-standalone
```

然后用 [Inno Setup 6](https://jrsoftware.org/isinfo.php) 生成安装包：`ISCC.exe /DArch=arm64 installer\QCOM-WinVM.iss` 和 `ISCC.exe /DArch=x64 installer\QCOM-WinVM.iss`。

## 架构

```
src/QCOM-WinVM.Core      与 UI 无关的核心库
  Ps.cs               .NET 值 → PowerShell 字面量(单引号转义，包括弯引号)
  HyperVScripts.cs    生成全部 Hyper-V 脚本(纯函数)
  PowerShellRunner.cs 以 -EncodedCommand 启动 powershell.exe，UTF-8 输出，解析 ##JSON## 标记行和 CLIXML 错误
  HyperVService.cs    异步 API + JSON 反序列化 + 常见错误提示
  NewVmSpec.cs        新建参数及其校验(Windows 11 最低要求)
  IsoLocator.cs       查找已下载的 ISO，优先 Arm64
  Loc*.cs             界面本地化(中文 / English 字符串表)
  AppSettings.cs      用户偏好(JSON)；AppLog.cs 按天滚动日志
src/QCOM-WinVM.App       WPF 界面(MainWindow / NewVmWindow / SwitchesWindow / NewSwitchWindow / OptionsWindow / AboutWindow / InputDialog)
```

每个操作都启动一个 PowerShell 进程，加载 Hyper-V 模块大约要 1 秒。后续可以换成常驻 runspace 或直接调用 WMI(`root\virtualization\v2`)，让界面更快。

## 已知限制

- 控制台在单独的窗口中打开。
- 不支持多块硬盘或网卡、USB 直通和共享文件夹。

## License

Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.  
SPDX-License-Identifier: BSD-3-Clause。见 [LICENSE](LICENSE)。
