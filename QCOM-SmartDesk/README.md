<!-- Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved. -->
<!-- SPDX-License-Identifier: BSD-3-Clause -->

# QCOM-SmartDesk

[简体中文](README.zh-CN.md) | **English** | [Usage guide](docs/USAGE.md)

Documents, spreadsheets, presentations and PDF in one small, native Windows app. It is written in C++ on the Win32 API and works offline.

## Features

| Module | Highlights |
|---|---|
| **Writer** | Styles, tables, pictures, headers/footers, table of contents, footnotes, comments, track changes, spell check |
| **Sheet** | Formulas including dynamic arrays, charts, conditional formatting, AutoFilter, data validation |
| **Slides** | Masters and themes, shapes, tables, transitions, animations, presenter view |
| **PDF** | Search and copy, annotations, form filling, text editing, page operations, encryption |

The UI is available in English and Chinese, with light and dark themes, document tabs and AutoSave.

**File formats**: reads and writes DOCX, XLSX and PPTX; imports `.doc`, `.xls`, `.ppt`, `.wps`, `.et` and `.dps`; exports to PDF.

## Download

Get the installer from the [QCOM-SmartDesk 1.0.0 release](https://github.com/qualcomm/apphub/releases/tag/QCOM-SmartDesk-v1.0.0). Requires Windows 10 (1809) or later.

| Installer | For |
|---|---|
| `win-arm64` | Windows 11 on Arm (recommended) |
| `win-arm64ec` | Windows 11 on Arm, ARM64EC build |
| `win-x64` | Intel / AMD PCs; also runs on Windows 11 on Arm under Prism emulation |

## Build

Needs Visual Studio 2022 or later (ARM64, ARM64EC and x64 tools), the Windows SDK and, for installers, Inno Setup 6.

```powershell
.\build.ps1               # all three architectures
.\build.ps1 -Installer    # also build the installers
```

## License

Copyright (c) 2026 Qualcomm Innovation Center, Inc. [BSD-3-Clause](LICENSE). The installer's Chinese messages are a third-party translation under the MIT License; see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
