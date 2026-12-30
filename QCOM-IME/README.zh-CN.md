<!-- Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved. -->
<!-- SPDX-License-Identifier: BSD-3-Clause -->

# QCOM-IME（QCOM输入法）

一个基于 Windows 文本服务框架（TSF）从零编写的中文输入法。**拼音、五笔86、五笔98 合在一个输入法里**，装哪几个自己选，用 `Ctrl+~` 切换。支持 x64 和 Arm64 版 Windows，64 位和 32 位程序里都能用。当前版本 1.0.0。

> **中文** | [English](README.md)

## 特点

- **一个输入法，方案可选**：系统输入法列表里只有一个 **QCOM输入法**。安装向导可多选**拼音**和**五笔**（86 版、98 版或两者），只部署所选词库；按 `Ctrl+~` 在已安装的方案间切换，选择会记住。
- **装好即用**：安装程序自动把 QCOM输入法加到当前用户的输入法列表，装完按 `Win+空格` 切换即可。
- **候选窗**：圆角卡片跟随光标，顶部显示拼音分词和当前方案，适配浅色/深色主题和高分屏；支持方向键移动高亮、鼠标点选和滚轮翻页。
- **紧凑联想条**：词语上屏后弹出一条无标题的小悬浮条，按数字或点击即可连续输入；按住任意位置可以拖动。
- **任务栏按钮**：图标显示“中 / 五 / 英”；单击切换中英文，右键切换方案、开关联想。
- **三种架构**：通用安装包 `QCOM-IME_Setup.exe` 在 x64 和 Arm64 Windows 上自动识别架构，并同时安装 32 位 DLL；另有 x64、Arm64 专用安装包。
- **轻量**：核心是一个约 1700 行的 C++ 单文件（`src/qcom-ime.cpp`），不依赖第三方运行库（静态链接 CRT）。
- **本地运行**：词库放在本机，打字和安装都不联网、不上传任何内容。
- **开源词库**：拼音来自 rime-ice，五笔86 来自 rime-wubi，五笔98 来自 98wubi-tables。

## 状态与限制

这是一个个人项目，功能刻意保持精简。

已验证：
- 四个 DLL 的架构和导出正确，在原生 Arm64、模拟 x64、x86 三种测试进程中都能被系统创建并激活为当前输入法。
- 拼音、五笔86、五笔98 的词库查询在三种架构上与词库数据逐项一致（抽样 1405 项）。

**尚未系统验证**：各类日常应用里的打字、任务栏按钮的实际显示，以及完整的静默安装和卸载流程；“自动添加到输入法列表”只在 Arm64 机器上单独验证过添加和移除调用。`test\ui_test.cpp` 用自带的 TSF 文本存储测试了组字、候选窗、联想、鼠标选词和模式切换；人工验证项见 [docs/USER_GUIDE.md](docs/USER_GUIDE.md) 的“验证清单”。

未实现：云端联想、简拼、用户词频学习、设置界面、五笔 `z` 万能键和拆字提示。

## 快速开始

1. 从 [Releases 页面](https://github.qualcomm.com/changgen/QCOM-IME/releases/latest) 下载 `QCOM-IME_Setup.exe` 并运行，在管理员授权窗口点“是”，勾选需要的输入方案（拼音、五笔 86 版 / 98 版），点“立即安装”。
2. 按 `Win+空格` 切到 **QCOM输入法**（安装程序已自动添加；如未出现，见使用指南的“添加到输入法列表”）。
3. 如果是在已安装的电脑上重新安装，**请先注销并重新登录**，否则已打开的程序仍在用之前加载的文件。
4. 打开记事本输入：拼音打 `nihao` 按空格，五笔打 `wqvb`，都得到“你好”。

完整说明见 [docs/USER_GUIDE.md](docs/USER_GUIDE.md)。

## 常用按键

| 按键 | 作用 |
|---|---|
| `Ctrl+~`（或 `Ctrl+``） | 循环切换：拼音 → 五笔86 → 五笔98 |
| 单按 `Shift` | 中文 / 英文切换 |
| 空格 | 选高亮的候选（默认第 1 个） |
| `←` `→` | 移动高亮 |
| `1`–`9` | 选对应候选 |
| `-` / `=`，`PageUp` / `PageDown` | 候选翻页 |
| `Esc` | 取消输入，或关闭联想条 |

## 目录结构

```text
QCOM-IME/
  LICENSE                   BSD 3-Clause 许可证
  README.zh-CN.md           本文件
  src/qcom-ime.cpp, qcom-ime.def    输入法源码（TSF 文本服务 DLL）
  installer/                安装程序源码、清单和打包脚本 package.ps1
  data/                     生成的词库（dict.txt、wubi.txt、wubi98.txt、assoc.txt）
  third_party/              第三方开源词表（原样保存，含许可证和来源记录 SOURCE.md）
  tools/                    build_dicts.py（生成词库）、check_env.ps1（检查编译环境）
  THIRD_PARTY.md            第三方组件清单与分发注意事项
  build.ps1                 分别编译 x86 / x64 / Arm64 三个 DLL
  install.ps1               开发期手动注册脚本（需要管理员）
  out/                      编译产物：x86、x64、arm64、arm64x
  dist/                     构建输出：安装包（通过 Releases 发布）和 SHA256SUMS.txt
  test/                     TSF 集成测试、引擎测试和界面测试
  docs/                     用户指南、实现说明（中英文 Word）
```

## 构建

需要 Visual Studio 2022（含 x86、x64、Arm64 的 C++ 工具集）和 Windows SDK 10.0.26100。这些工具体积很大且有各自的许可，没有放进项目；用下面的脚本检查是否齐全：

```powershell
powershell -ExecutionPolicy Bypass -File tools\check_env.ps1
```

项目本身**没有第三方代码库**（只用 Windows SDK 系统库，C 运行库静态链接）。第三方内容只有三个来源的开源词表，已放在 `third_party\`，词库可以用 `python tools\build_dicts.py` 从它们重新生成（只需 Python 标准库）。

```powershell
powershell -ExecutionPolicy Bypass -File installer\package.ps1
```

脚本依次编译 x86、x64、Arm64 和 ARM64X 四个版本，打成 CAB，再生成 `dist` 目录下的三个安装包：`QCOM-IME_Setup.exe`（通用）、`QCOM-IME_Setup_x64.exe`、`QCOM-IME_Setup_arm64.exe`。如果输出文件被占用，先删除旧安装包再重试。

引擎测试（不需要安装，不需要管理员）：

```powershell
cd test
# 编译 engine_test.cpp 后运行（程序可放在仓库内任意目录，如 test\engine\<arch>\）
# 它直接读取 data\ 词库和 test\tests.txt；换词库后需同步更新该清单
# ui_test.cpp（界面与输入行为测试，需要桌面会话）：用同样方式编译和运行
```

## 工作原理（简述）

输入法 DLL 会被注入到宿主进程，所以 DLL 的架构必须和宿主进程一致：

| 宿主进程 | 使用的 DLL |
|---|---|
| 32 位进程 | `x86\QCOM-IME.dll`（通过 32 位注册表视图注册） |
| x64 进程（x64 Windows） | `x64\QCOM-IME.dll` |
| Arm64 / Arm64EC 进程（Arm64 Windows） | `arm64x\QCOM-IME.dll`（ARM64X，同时含 Arm64 和 Arm64EC 代码） |

在 Arm64 Windows 上，模拟的 x64 进程也能加载并激活 `arm64x` 版本（测试进程已验证）。更多细节见实现说明文档。

## 词库与许可

| 用途 | 来源 |
|---|---|
| 拼音 | [rime-ice](https://github.com/iDvel/rime-ice)（[GPL-3.0](https://github.com/iDvel/rime-ice/blob/main/LICENSE)） |
| 五笔86 | [rime-wubi](https://github.com/rime/rime-wubi)（[LGPL-3.0](https://github.com/rime/rime-wubi/blob/master/LICENSE)） |
| 五笔98 | [yanhuacuo/98wubi-tables](https://github.com/yanhuacuo/98wubi-tables)（[Unlicense](https://github.com/yanhuacuo/98wubi-tables/blob/6b8b6fb9d3c34e0d5e3b17211e1f1c100e7eb697/LICENSE)） |

本项目的源码采用 [BSD 3-Clause 许可证](LICENSE)（详见文末“许可证”一节）。以下是随项目分发的第三方词表：词表原样保存在 `third_party\`，安装包会把许可证文本装到 `C:\Program Files\QCOM-IME\licenses\`。rime-ice（GPL-3.0）和 rime-wubi（LGPL-3.0）在分发时需要遵守相应条款；五笔98 码表采用 Unlicense（公共领域贡献），但上游没有记录词条最初的整理过程，建议发布前由法务确认。详见 [THIRD_PARTY.md](THIRD_PARTY.md)。`data\` 里生成的词库不适用 BSD，见 [data/LICENSE.md](data/LICENSE.md)。这不是法律意见。

## 许可证

Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.

[BSD 3-Clause 许可证](LICENSE)。
