<!-- Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved. -->
<!-- SPDX-License-Identifier: BSD-3-Clause -->

# QCOM-SmartDesk

**简体中文** | [English](README.md) | [使用说明](docs/USAGE.zh-CN.md)

文字、表格、演示和 PDF，集于一个小巧的 Windows 原生应用。使用 C++ 和 Win32 API 编写，离线运行。

## 功能

| 模块 | 主要功能 |
|---|---|
| **文字** | 样式、表格、图片、页眉页脚、目录、脚注、批注、修订、拼写检查 |
| **表格** | 公式（含动态数组）、图表、条件格式、自动筛选、数据验证 |
| **演示** | 母版和主题、形状、表格、切换和动画、演示者视图 |
| **PDF** | 查找和复制、注释、表单填写、修改文字、页面操作、加密 |

界面支持中文和英文、浅色和深色主题、文档标签和自动保存。

**文件格式**：读写 DOCX、XLSX、PPTX；导入 `.doc`、`.xls`、`.ppt`、`.wps`、`.et`、`.dps`；可导出 PDF。

## 下载

到 [QCOM-SmartDesk 1.0.0 Release](https://github.com/qualcomm/apphub/releases/tag/QCOM-SmartDesk-v1.0.0) 下载安装包。需要 Windows 10（1809）或更高版本。

| 安装包 | 适用电脑 |
|---|---|
| `win-arm64` | Windows 11 on Arm（推荐） |
| `win-arm64ec` | Windows 11 on Arm，ARM64EC 版本 |
| `win-x64` | Intel / AMD 电脑；也可在 Windows 11 on Arm 上通过 Prism 模拟运行 |

## 编译

需要 Visual Studio 2022 或更高版本（含 ARM64、ARM64EC、x64 工具）、Windows SDK；制作安装包还需要 Inno Setup 6。

```powershell
.\build.ps1               # 编译三种架构
.\build.ps1 -Installer    # 同时生成安装包
```

## 许可证

Copyright (c) 2026 Qualcomm Innovation Center, Inc.，[BSD-3-Clause](LICENSE)。安装程序的中文界面文字是第三方翻译，采用 MIT 许可证，见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。
