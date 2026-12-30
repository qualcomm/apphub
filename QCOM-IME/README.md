<!-- Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved. -->
<!-- SPDX-License-Identifier: BSD-3-Clause -->

# QCOM-IME (QCOM Input Method)

[中文](README.zh-CN.md) | **English**

A small Chinese input method written from scratch on the Windows Text Services Framework (TSF). **Pinyin, Wubi 86 and Wubi 98 live in one input method**: install the ones you want and switch with `Ctrl+~`. It runs on x64 and Arm64 Windows, in both 64-bit and 32-bit programs. Current version: 1.0.0.

## Features

- **One input method, your choice of schemes**: a single **QCOM输入法** entry in Windows. The setup wizard lets you pick **Pinyin** and/or **Wubi** (86, 98 or both) and deploys only those dictionaries; `Ctrl+~` cycles through them and the choice is remembered.
- **Ready after setup**: the installer adds QCOM输入法 to the current user's input-method list, so `Win+Space` is all it takes.
- **Candidate window**: a rounded card that follows the caret and shows the pinyin syllables and current scheme; light/dark themes and HiDPI, arrow-key highlight, mouse selection and wheel paging.
- **Compact suggestion bar**: after a word is committed, a small untitled bar offers likely next words; take them with a digit or a click, and drag it from anywhere.
- **Taskbar button**: shows 中 / 五 / 英; click to toggle Chinese / English, right-click to switch scheme or turn suggestions on or off.
- **Three architectures**: the universal `QCOM-IME_Setup.exe` detects x64 or Arm64 Windows and also installs the 32-bit DLL; x64-only and Arm64-only installers are provided too.
- **Lightweight**: the core is a single C++ file of about 1,700 lines (`src/qcom-ime.cpp`) with no third-party runtime (the CRT is linked statically).
- **Runs locally**: dictionaries stay on your machine; neither typing nor setup makes network connections or uploads anything.
- **Open dictionaries**: Pinyin from rime-ice, Wubi 86 from rime-wubi, Wubi 98 from 98wubi-tables.

## Status and limits

This is a personal project and is deliberately small.

Verified:
- The four DLLs have the correct architecture and exports, and the system can create and activate them as the current input method in native Arm64, emulated x64 and x86 test processes.
- Dictionary lookups for Pinyin, Wubi 86 and Wubi 98 match the dictionary data item by item on all three architectures (1,405 sampled items).

**Not yet systematically verified**: typing across everyday applications, how the taskbar button looks, and the complete silent install and uninstall flow; adding to the input-method list was checked only by testing the add and remove calls on an Arm64 machine. `test\ui_test.cpp` drives composition, the candidate window, suggestions, mouse selection and mode switching against its own TSF text store; the manual list is under "Verification checklist" in [docs/USER_GUIDE.en.md](docs/USER_GUIDE.en.md).

Not implemented: cloud suggestions, abbreviated pinyin, learning from user frequency, a settings window, the Wubi `z` wildcard and character-decomposition hints.

## Quick start

1. Download `QCOM-IME_Setup.exe` from [Releases](https://github.qualcomm.com/changgen/QCOM-IME/releases/latest) and run it, click Yes at the administrator prompt, select the schemes you want (Pinyin, Wubi 86 / 98), and click Install.
2. Switch to **QCOM输入法** with `Win+Space` (setup has already added it; if it is missing, see "Add it to the input-method list" in the user guide).
3. If you reinstalled over an existing installation, **sign out and back in first**, or programs that are already open keep using the files they had loaded.
4. Open Notepad and type: with Pinyin, `nihao` then Space gives 你好; with Wubi, `wqvb` gives 你好.

The full guide is in [docs/USER_GUIDE.en.md](docs/USER_GUIDE.en.md).

## Common keys

| Key | Action |
|---|---|
| `Ctrl+~` (or `Ctrl+``) | Cycle: Pinyin > Wubi 86 > Wubi 98 |
| `Shift` alone | Toggle Chinese / English |
| Space | Pick the highlighted candidate (the first by default) |
| `←` `→` | Move the highlight |
| `1`-`9` | Pick that candidate |
| `-` / `=`, `PageUp` / `PageDown` | Page through candidates |
| `Esc` | Cancel the input, or close the suggestion bar |

## Layout

```text
QCOM-IME/
  LICENSE                   BSD 3-Clause License
  README.md, README.zh-CN.md   this file (English / Chinese)
  src/qcom-ime.cpp, qcom-ime.def    input method source (TSF text service DLL)
  installer/                installer source, manifest and packaging script package.ps1
  data/                     generated dictionaries (dict.txt, wubi.txt, wubi98.txt, assoc.txt)
  third_party/              third-party open-source word tables (stored unmodified, with licenses and SOURCE.md records)
  tools/                    build_dicts.py (regenerate dictionaries), check_env.ps1 (check the build environment)
  THIRD_PARTY.md            third-party components and distribution notes
  build.ps1                 builds the x86 / x64 / Arm64 DLLs separately
  install.ps1               developer-time manual registration script (needs administrator)
  out/                      build outputs: x86, x64, arm64, arm64x
  dist/                     build output: installers (published under Releases) and SHA256SUMS.txt
  test/                     TSF integration test, engine test and UI test
  docs/                     user guide (zh / en) and implementation notes (Word, zh / en)
```

## Build

You need Visual Studio 2022 (with the C++ toolsets for x86, x64 and Arm64) and Windows SDK 10.0.26100. These tools are large and carry their own licenses, so they are not included in the project; check that everything is present with:

```powershell
powershell -ExecutionPolicy Bypass -File tools\check_env.ps1
```

The project has **no third-party code library** (it uses only Windows SDK system libraries and links the C runtime statically). The only third-party content is open-source word tables from three sources, kept in `third_party\`; the dictionaries can be regenerated from them with `python tools\build_dicts.py` (Python standard library only).

```powershell
powershell -ExecutionPolicy Bypass -File installer\package.ps1
```

The script builds the x86, x64, Arm64 and ARM64X variants in turn, packs them into a CAB, and produces three installers in `dist`: `QCOM-IME_Setup.exe` (universal), `QCOM-IME_Setup_x64.exe` and `QCOM-IME_Setup_arm64.exe`. If the output file is locked, delete the old installer and retry.

Engine test (no installation and no administrator rights needed):

```powershell
cd test
# compile engine_test.cpp and run it (from anywhere inside the repository, e.g. test\engine\<arch>\)
# it reads the dictionaries in data\ and test\tests.txt; update that list when a dictionary changes
# ui_test.cpp (UI and typing behaviour, needs a desktop session): compile and run it the same way
```

## How it works (short)

An input method DLL is injected into the host process, so the DLL architecture must match the host:

| Host process | DLL used |
|---|---|
| 32-bit process | `x86\QCOM-IME.dll` (registered in the 32-bit registry view) |
| x64 process (x64 Windows) | `x64\QCOM-IME.dll` |
| Arm64 / Arm64EC process (Arm64 Windows) | `arm64x\QCOM-IME.dll` (ARM64X: contains both Arm64 and Arm64EC code) |

On Arm64 Windows an emulated x64 process can also load and activate the `arm64x` build (verified with a test process). See the implementation notes for details.

## Dictionaries and licenses

| Use | Source |
|---|---|
| Pinyin | [rime-ice](https://github.com/iDvel/rime-ice) ([GPL-3.0](https://github.com/iDvel/rime-ice/blob/main/LICENSE)) |
| Wubi 86 | [rime-wubi](https://github.com/rime/rime-wubi) ([LGPL-3.0](https://github.com/rime/rime-wubi/blob/master/LICENSE)) |
| Wubi 98 | [yanhuacuo/98wubi-tables](https://github.com/yanhuacuo/98wubi-tables) ([Unlicense](https://github.com/yanhuacuo/98wubi-tables/blob/6b8b6fb9d3c34e0d5e3b17211e1f1c100e7eb697/LICENSE)) |

The source code of this project is under the [BSD 3-Clause License](LICENSE) (see the License section at the end). About the third-party word tables shipped with it: the word tables are stored unmodified in `third_party\`, and the installer places the license texts in `C:\Program Files\QCOM-IME\licenses\`. rime-ice (GPL-3.0) and rime-wubi (LGPL-3.0) must be honored when you distribute; the Wubi 98 table is under the Unlicense (public domain dedication), but upstream does not record how its entries were originally compiled, so a legal review is advisable before release. See [THIRD_PARTY.md](THIRD_PARTY.md). The dictionaries generated in `data\` are not under BSD; see [data/LICENSE.md](data/LICENSE.md). This is not legal advice.

## License

Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.

[BSD 3-Clause License](LICENSE).
