<!-- Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved. -->
<!-- SPDX-License-Identifier: BSD-3-Clause -->

# 第三方组件 / Third-Party Components

QCOM-IME 的**代码**没有使用任何第三方库：只依赖 Windows SDK 的系统库，C 运行库为静态链接（`/MT`）。
QCOM-IME's **code** uses no third-party library: it depends only on Windows SDK system libraries, and the C runtime is linked statically (`/MT`).

随项目分发的第三方内容只有三个来源的开源**词表**（数据），原样保存在 `third_party/`：
The only third-party content shipped is open-source **word tables** from three sources (data), stored unmodified under `third_party/`:

| 组件 / Component | 用途 / Use | 许可证 / License | 位置 / Location |
|---|---|---|---|
| [rime-ice](https://github.com/iDvel/rime-ice) | 拼音词库 / Pinyin | [GPL-3.0](https://github.com/iDvel/rime-ice/blob/main/LICENSE) | `third_party/rime-ice/` |
| [rime-wubi](https://github.com/rime/rime-wubi) | 五笔86 / Wubi 86 | [LGPL-3.0](https://github.com/rime/rime-wubi/blob/master/LICENSE) | `third_party/rime-wubi/` |
| [98wubi-tables](https://github.com/yanhuacuo/98wubi-tables) | 五笔98 / Wubi 98 | [Unlicense](https://github.com/yanhuacuo/98wubi-tables/blob/6b8b6fb9d3c34e0d5e3b17211e1f1c100e7eb697/LICENSE) | `third_party/yanhuacuo-98wubi-tables/` |

每个目录里有 `SOURCE.md`（来源、下载地址、文件大小和 SHA-256）和上游的许可证或说明文件。
Each folder has a `SOURCE.md` (origin, download URLs, size and SHA-256) and the upstream license or readme.

## 词库如何生成 / How the dictionaries are built

`data/dict.txt`、`data/wubi.txt`、`data/wubi98.txt` 和联想词表 `data/assoc.txt`（由 rime-ice base 词库的多字词切分）由脚本从上述词表生成，只用 Python 标准库：
The three dictionaries in `data/` and the suggestion list `data/assoc.txt` (split from the multi-character words of rime-ice base) are generated from those tables by a script that uses only the Python standard library:

```powershell
python tools\build_dicts.py            # 生成 / generate
python tools\build_dicts.py --check    # 校验与现有文件是否逐字节一致 / verify byte-for-byte
```

生成的词库是上述词表的衍生数据（去掉了拼音音节间的空格、合并重复条目、统一格式）。
The generated dictionaries are derived data of those tables (pinyin syllable spaces removed, duplicates merged, format unified).

## 分发注意 / Distribution notes

- 安装包会把许可证文本安装到 `C:\Program Files\QCOM-IME\licenses\`。 / The installer places the license texts in `C:\Program Files\QCOM-IME\licenses\`.
- rime-ice 为 GPL-3.0、rime-wubi 为 LGPL-3.0：分发包含它们（或其衍生词库）的安装包时，请遵守相应条款，包括提供许可证文本和对应的数据来源。 / rime-ice is GPL-3.0 and rime-wubi is LGPL-3.0: when you distribute an installer that contains them (or dictionaries derived from them), follow the corresponding terms, including providing the license text and the data source.
- 五笔98 码表来自 yanhuacuo/98wubi-tables，上游以 Unlicense 放入公共领域。上游没有记录词条和编码最初是怎样整理的，建议发布前由法务确认。 / The Wubi 98 table comes from yanhuacuo/98wubi-tables, which places it in the public domain under the Unlicense. Upstream does not record how the entries and codes were originally compiled; a legal review is advisable before release.
- 这里不是法律意见。 / This is not legal advice.

## 构建工具（未放入项目）/ Build tools (not included in the project)

编译需要下列工具，它们体积大且有各自的许可，因此**不放进项目**，只用 `tools/check_env.ps1` 检查是否已安装：
These are needed to build; they are large and carry their own licenses, so they are **not** vendored. `tools/check_env.ps1` checks that they are installed:

- Visual Studio 2022（含 MSVC x86、x64、ARM64 工具集）/ Visual Studio 2022 with the MSVC x86, x64 and ARM64 toolsets
- Windows SDK 10.0.26100（或更新）/ Windows SDK 10.0.26100 or newer
- Python 3.8+（仅用于生成词库，标准库即可）/ Python 3.8+ (only to regenerate dictionaries; standard library is enough)

## License / 许可证

This file is part of QCOM-IME. Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
Licensed under the [BSD 3-Clause License](LICENSE).

本文件属于 QCOM-IME 项目，采用 BSD 3-Clause 许可证。
