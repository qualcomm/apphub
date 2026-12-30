<!-- Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved. -->
<!-- SPDX-License-Identifier: BSD-3-Clause -->

# QCOM-IME User Guide

[中文](USER_GUIDE.md) | **English**

Version: QCOM-IME 1.0.0　|　System: Windows 10 / 11 (x64 or Arm64)

## Contents

1. [Install](#1-install)
2. [Add it to the input-method list](#2-add-it-to-the-input-method-list)
3. [Basic typing](#3-basic-typing)
4. [The three input methods](#4-the-three-input-methods)
5. [Key reference](#5-key-reference)
6. [Punctuation](#6-punctuation)
7. [Reinstall, uninstall and settings](#7-reinstall-uninstall-and-settings)
8. [Troubleshooting](#8-troubleshooting)
9. [Verification checklist](#9-verification-checklist)
10. [What to include when reporting a problem](#10-what-to-include-when-reporting-a-problem)

---

## 1. Install

Download the installer from the [Releases page](https://github.qualcomm.com/changgen/QCOM-IME/releases/latest). There are three; use the one that fits:

| Installer | For |
|---|---|
| `QCOM-IME_Setup.exe` | x64 and Arm64 (use this if unsure) |
| `QCOM-IME_Setup_x64.exe` | x64 only |
| `QCOM-IME_Setup_arm64.exe` | Arm64 only |

1. Run the installer.
2. Click Yes at the Windows administrator prompt. The installer needs administrator rights because it writes to `C:\Program Files` and registers the input method.
3. In the setup wizard, check the input schemes you want (**Pinyin**; **Wubi** in **86**, **98**, or **86 + 98** edition), click Install, and click Finish when done. All dictionaries are in the installer; nothing else needs downloading.
4. Switch to QCOM输入法 with `Win+Space`.
5. **If you reinstalled over an existing installation, sign out and back in once.** Programs that were already open still hold the previous input-method files; only a fresh sign-in loads the new ones.

The installer deploys the DLLs that match your system:

| Your system | DLLs installed |
|---|---|
| Arm64 Windows | `arm64x` and `x86` |
| x64 Windows | `x64` and `x86` |

Install location: `C:\Program Files\QCOM-IME`.

Silent install (from an **administrator** terminal):

```powershell
.\QCOM-IME_Setup.exe /S                    # installs Pinyin, Wubi 86 and Wubi 98
.\QCOM-IME_Setup.exe /S /pinyin /wubi86    # installs selected schemes (/wubi98 or /modes=1..7 also supported)
```

## 2. Add it to the input-method list

The installer adds **QCOM输入法** to the current user's input-method list, so you can switch to it with `Win+Space` right away.

If it is not there (for example, setup was elevated with a different administrator account, or Windows has no Chinese language), add it manually:

1. Open Settings > Time & language > Language & region.
2. Next to "Chinese (Simplified, China)" click "..." > Language options.
3. Under "Keyboards" click "Add a keyboard" and choose **QCOM输入法**.
4. Switch to QCOM输入法 with `Win+Space` or the input indicator at the right of the taskbar.

If you cannot find QCOM输入法 in the list, see [Troubleshooting](#8-troubleshooting).

## 3. Basic typing

Pinyin as an example:

1. Switch to QCOM输入法 and open Notepad.
2. Type `nihao`. The underlined letters appear at the caret and a candidate window pops up: the pinyin split into syllables (`ni'hao`) and the current scheme on top, numbered candidates below.
3. Press Space for the highlighted candidate (the first by default), or a digit for that candidate.
4. The text is committed.

While typing:

- Backspace removes the last letter.
- `Esc` cancels the whole input.
- Enter commits the **raw letters** you typed (useful for English words).

**Continuing after a partial selection**: for a long pinyin string with no matching word as a whole, the input method offers candidates for shorter prefixes. After you pick one, the remaining pinyin stays in the input so you can keep going.

### Candidate window

- It follows the caret, including after a new line or scrolling, and follows the Windows light/dark theme.
- `←` `→` move the highlight and Space takes it.
- You can also click a candidate or the page arrows, and turn pages with the mouse wheel.

### Suggestion bar

After a word is committed, a small bar near the caret lists words that often follow (up to 9).

| Action | Result |
|---|---|
| Press a digit or click a word | Types it and suggests the next word |
| `Esc` | Closes the bar |
| Any other key | Closes the bar; the key acts as usual |
| Press anywhere on it and move | Drags the bar |
| About 5 seconds without action | It disappears (not while the mouse is on it) |

After dragging, it stays put while you keep taking suggestions, and returns to the caret after your next typed word. To turn suggestions off, untick "词语联想" in the taskbar button's right-click menu.

---

## 4. The three input methods

Use `Ctrl+~` to cycle through them:

**Pinyin > Wubi 86 > Wubi 98 > Pinyin**

- `Ctrl+~` is `Ctrl+Shift+`` ` ``, where `` ` `` is the key at the top left of the keyboard, left of `1`.
- You can also press `Ctrl+`` without Shift.
- QCOM-IME registers as a single **QCOM输入法** entry in `Win+Space`; `Ctrl+~` and the taskbar button's right-click menu cycle only through the schemes selected during installation.
- A compact badge pill near the caret shows the newly selected scheme ("拼音", "五笔86", "五笔98") and disappears after about 1 second.
- Your chosen scheme is remembered across programs.
- To add or remove schemes, run the installer again: the wizard pre-selects the installed ones, and the dictionaries of unticked schemes are removed.

### Taskbar button

| Icon | Meaning |
|---|---|
| 中 | Chinese, Pinyin |
| 五 | Chinese, Wubi (86 or 98) |
| 英 | English |

Click it to toggle Chinese / English. Right-click for a menu that turns Chinese input on or off (中文输入), selects an installed scheme, and turns suggestions (词语联想) on or off.

### Pinyin

- Type full pinyin, such as `zhongguo` for 中国.
- An unfinished syllable also gets completions: typing `zhongg` lists words that start with it.
- Each page shows 9 candidates; page with `-` and `=` (or `PageUp` and `PageDown`).

### Wubi 86 / Wubi 98

- Wubi 86 uses the 86 table and Wubi 98 uses the 98 table. The codes differ, so pick the version you are used to.
- Up to 4 codes.
- **With 4 codes and a single candidate, the character is committed automatically**; no Space is needed.
- If you type a 5th letter after 4 codes, the first candidate is committed first and the new letter starts the next character.
- Space picks the first candidate; digits pick others.
- If you type a code that does not exist, Space clears the input instead of typing the letters.
- Before you reach 4 codes the candidate window shows characters that the code can complete to, so even one or two codes show common characters.

## 5. Key reference

| Key | Action |
|---|---|
| Letters `a`-`z` | Type pinyin or Wubi codes |
| Space | Pick the highlighted candidate (the first by default) |
| `←`, `→` | Move the highlight |
| `1`-`9` | Pick candidate 1-9 on the current page, or a suggestion while the bar is shown |
| `-`, `PageUp` | Previous page |
| `=`, `PageDown` | Next page |
| Backspace | Delete one letter; cancels when empty |
| `Esc` | Cancel the input, or close the suggestion bar |
| Enter | Commit the typed letters as they are |
| `Shift` alone | Toggle Chinese / English (the taskbar button icon changes; no popup) |
| `Ctrl+~` or `Ctrl+`` | Cycle Pinyin / Wubi 86 / Wubi 98 |

Notes:

- In English mode QCOM-IME intercepts no letters; you type English directly.
- Combinations that hold `Ctrl` or `Alt` (such as `Ctrl+C`) are not intercepted, so shortcuts work as usual.
- `Shift` must be pressed **on its own** to toggle. If you press another key with it (for example `Shift+A`), the mode does not toggle.

## 6. Punctuation

In Chinese mode these punctuation marks are converted to Chinese punctuation:

| Keyboard | Output | Keyboard | Output |
|---|---|---|---|
| `,` | ， | `Shift+,` (`<`) | 《 |
| `.` | 。 | `Shift+.` (`>`) | 》 |
| `/` | 、 | `Shift+/` (`?`) | ？ |
| `;` | ； | `Shift+;` (`:`) | ： |
| `\` | 、 | `Shift+\` (`|`) | ｜ |
| `Shift+1` (`!`) | ！ | `Shift+4` (`$`) | ￥ |
| `Shift+6` (`^`) | …… | `Shift+-` (`_`) | —— |
| `Shift+9` (`(`) | （ | `Shift+0` (`)`) | ） |

Tips:

- Pressing punctuation while typing commits the highlighted candidate first, then outputs the punctuation.
- Quotes, square brackets and braces are not converted and come out as plain English characters.

## 7. Reinstall, uninstall and settings

### Reinstall

Run the installer again to install over the existing files. The wizard pre-selects the installed schemes. If a DLL is in use by a running program, the installer renames it and deletes it after a reboot. **Sign out and back in after reinstalling.**

For a silent reinstall, pass the scheme switches (for example `/S /pinyin`); without them all schemes are installed.

### Uninstall

Either:

- In Settings > Apps > Installed apps, find **QCOM输入法** and uninstall it.
- Or run from a command line:

  ```powershell
  "C:\Program Files\QCOM-IME\setup.exe" /uninstall
  ```

  Add `/S` for a silent uninstall (from an administrator terminal).

Uninstalling removes QCOM输入法 from the current user's input-method list, unregisters it and removes the program folder. Files in use are cleaned up after a reboot.

### Settings

QCOM-IME has no settings window; the scheme and suggestions are switched from the taskbar button's right-click menu and stored in the current user's registry:

| Location | Meaning |
|---|---|
| `HKCU\Software\QCOM-IME\Mode` | Current scheme: 0 Pinyin, 1 Wubi 86, 2 Wubi 98 |
| `HKCU\Software\QCOM-IME\Assoc` | Suggestions: 1 on (default), 0 off |

### Dictionary files

In `C:\Program Files\QCOM-IME` (dictionaries and tables are installed only for the schemes you selected):

| File | Content | License (on GitHub) |
|---|---|---|
| `dict.txt` | Pinyin dictionary, about 891,000 entries (from [rime-ice](https://github.com/iDvel/rime-ice)) | [GPL-3.0](https://github.com/iDvel/rime-ice/blob/main/LICENSE) |
| `wubi.txt` | Wubi 86 table (from [rime-wubi](https://github.com/rime/rime-wubi)), about 137,000 entries | [LGPL-3.0](https://github.com/rime/rime-wubi/blob/master/LICENSE) |
| `wubi98.txt` | Wubi 98 table ([98wubi-tables](https://github.com/yanhuacuo/98wubi-tables)), about 113,000 entries | [Unlicense](https://github.com/yanhuacuo/98wubi-tables/blob/6b8b6fb9d3c34e0d5e3b17211e1f1c100e7eb697/LICENSE) |
| `assoc.txt` | Suggestion table, about 180,000 prefixes (built from [rime-ice](https://github.com/iDvel/rime-ice)) | [GPL-3.0](https://github.com/iDvel/rime-ice/blob/main/LICENSE) |

They are plain text, one entry per line as `code<Tab>word<Tab>weight`; larger weights come first. To customize, edit them with administrator rights and sign out and in again. A dictionary is read the first time a program uses the input method, so it does not slow startup.

## 8. Troubleshooting

**I cannot find QCOM输入法 in the list.**
Make sure you ran the installer and clicked Yes at the administrator prompt, then check that `C:\Program Files\QCOM-IME` exists. If it is still missing, sign out and back in, then add it under "Language options > Keyboards".

**I added it and switched to it, but no candidate window appears when I type letters.**
Sign out and back in once, and make sure QCOM输入法 is really the one selected at the bottom right. If it still fails, try Notepad; if Notepad works and one particular program does not, report that program and its architecture.

**Nothing changed after reinstalling.**
Programs that were open before the install (browser, editor, Explorer and so on) still use the DLL they had loaded. Sign out and back in.

**`Ctrl+~` does nothing.**
- Make sure the current input method is QCOM输入法 and not another one.
- Try `Ctrl+`` (without Shift) first.
- On non-US keyboards the backtick key may be elsewhere; it is the key under `Esc` and left of `1`.
- Some programs capture this combination; try Notepad.

**It does not work in some x64 program.**
This is worth reporting. On Arm64 Windows, native and emulated x64 programs share the same `arm64x` DLL. A test process showed that an emulated x64 process can load and activate it, but typing in a real x64 application has not been verified, so please report the program name.

**The character is wrong, or I cannot find a character.**
The dictionaries come from open-source projects and may have gaps or an order you do not like. Note the code and the character you expected and include both when you report it.

**Does it need the internet?**
No. Neither typing nor setup uses the network; all dictionaries are installed on your machine with the installer.

## 9. Verification checklist

Automated tests do not cover the range of real applications, so after installing please walk through this list yourself; it takes about 5 minutes:

- [ ] In Notepad type `nihao` + Space and get 你好.
- [ ] Type `zhongguo` + Space and get 中国.
- [ ] While typing, the unfinished code is underlined and the candidate window sits at the caret; it still follows after a new line or scrolling.
- [ ] After 中国, the suggestion bar appears; take a word with a digit or a click, drag the bar by holding it, close it with `Esc`.
- [ ] The 中/五/英 button on the taskbar toggles on click; its right-click menu switches the method and turns suggestions on or off.
- [ ] Press `Ctrl+~`; the tip near the caret shows "五笔86". Type `wqvb` and you should see two candidates, 你好 and 您好 (the first gives 你好); type `gg` + Space for 五; type `a` + Space for 工.
- [ ] Press `Ctrl+~` again; the tip shows "五笔98". Type `wqvb` and 你好 should also be there; `gg` should show 五 and 球; `a` should show 工 and 戈.
- [ ] Press `Ctrl+~` once more to return to "拼音".
- [ ] Press `Shift` alone; the taskbar button shows "英" and letters are typed directly; press it again to return to Chinese.
- [ ] Type `,` and `.` and get `，` and `。`.
- [ ] Switch to Wubi 86 with `Ctrl+~` and type in another program: it picks up Wubi 86 automatically.
- [ ] Type once in an x64 program and once in a 32-bit program (especially on an Arm64 machine).
- [ ] Uninstall through Settings > Apps, then confirm QCOM输入法 has disappeared from the input-method list.

## 10. What to include when reporting a problem

- Your Windows version and architecture (x64 or Arm64).
- The name of the program where it failed, and whether it is 32-bit, x64 or Arm64 (Task Manager's Details tab shows the architecture).
- The input method at the time (Pinyin / Wubi 86 / Wubi 98).
- Exactly which keys you pressed, what you expected, and what actually happened.

---

For more technical detail see the implementation notes (Chinese / English Word documents) in the `docs` folder.

## License

Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.

[BSD 3-Clause License](../LICENSE).
