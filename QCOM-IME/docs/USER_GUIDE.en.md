<!-- Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved. -->
<!-- SPDX-License-Identifier: BSD-3-Clause -->

# QCOM-IME User Guide

[中文](USER_GUIDE.md) | **English**

For QCOM-IME 1.0.0 on Windows 10 / 11 (x64 or Arm64).

## 1. Install

Download the installer from the [Releases page](https://github.qualcomm.com/changgen/QCOM-IME/releases/latest). Use `QCOM-IME_Setup.exe` if unsure (x64 and Arm64); x64-only and Arm64-only installers are also provided.

1. Run the installer and click Yes at the administrator prompt.
2. Select the schemes (Pinyin; Wubi 86, 98 or both) and click Install.
3. Switch to **QCOM输入法** with `Win+Space`.

If it is not listed, add the keyboard under Settings > Time & language > Language & region > Chinese (Simplified, China) > Language options.

Silent install (administrator terminal):

```powershell
.\QCOM-IME_Setup.exe /S                    # all schemes
.\QCOM-IME_Setup.exe /S /pinyin /wubi86    # selected schemes only (also /wubi98)
```

## 2. Type

Type the code (for example pinyin `nihao`) and press Space for the first candidate, or pick another with a digit or a click.

After a word is committed, a **suggestion bar** appears near the caret: take a word with a digit or a click, close it with `Esc`, or drag it elsewhere. To turn it off, untick "词语联想" in the taskbar button's right-click menu.

## 3. Switch input methods

- `Ctrl+~` (or `Ctrl+``): cycle through the installed schemes (Pinyin, Wubi 86, Wubi 98).
- `Shift` alone: toggle Chinese / English.
- Taskbar button (中 / 五 / 英): click to toggle Chinese / English, right-click to pick a scheme.

Wubi takes up to 4 codes; with 4 codes and a single candidate the character is committed automatically.

## 4. Common keys

| Key | Action |
|---|---|
| Space | Pick the highlighted candidate |
| `1`-`9` | Pick that candidate or suggestion |
| `←` `→` | Move the highlight |
| `-` `=` or `PageUp` `PageDown` | Change page |
| Backspace | Delete one letter |
| `Esc` | Cancel the input |
| Enter | Commit the typed letters as they are |

## 5. Punctuation

Chinese mode uses Chinese punctuation:

| Keyboard | Output | Keyboard | Output |
|---|---|---|---|
| `,` | ， | `<` | 《 |
| `.` | 。 | `>` | 》 |
| `/` or `\` | 、 | `?` | ？ |
| `;` | ； | `:` | ： |
| `!` | ！ | `$` | ￥ |
| `^` | …… | `_` | —— |
| `(` | （ | `)` | ） |

## 6. Reinstall and uninstall

- **Reinstall, or add or remove schemes:** run the installer again, then sign out and back in.
- **Uninstall:** remove **QCOM输入法** under Settings > Apps > Installed apps.

## License

This project uses the [BSD 3-Clause License](../LICENSE). Dictionary sources and licenses are listed in [THIRD_PARTY.md](../THIRD_PARTY.md).
