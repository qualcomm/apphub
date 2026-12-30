// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// Application-wide services: window routing, message loop, shared menus.
#pragma once
#include "util.h"

namespace qcsd {

enum class DocKind { Unknown, Writer, Sheet, Slides, Pdf };

// Shared command ids (each module adds its own from 1000 upward).
enum {
  CMD_NEW_DOC = 100, CMD_NEW_SHEET, CMD_NEW_SLIDES, CMD_OPEN, CMD_SAVE, CMD_SAVEAS, CMD_EXPORT_PDF, CMD_PRINT,
  CMD_PREVIEW, CMD_CLOSE, CMD_EXIT, CMD_ABOUT, CMD_HOME, CMD_LICENSE, CMD_PROPS,
  CMD_UNDO = 130, CMD_REDO, CMD_CUT, CMD_COPY, CMD_PASTE, CMD_SELALL, CMD_FIND, CMD_REPLACE, CMD_DELETE,
  CMD_ZOOMIN = 150, CMD_ZOOMOUT, CMD_ZOOM100,
  // application shell (handled by Frame / the start page, see frame.h)
  CMD_LANG_SYSTEM = 170, CMD_LANG_ZH, CMD_LANG_EN,
  CMD_THEME_SYSTEM = 175, CMD_THEME_LIGHT, CMD_THEME_DARK,
  CMD_TABS_TOGGLE = 180, CMD_RIBBON_TOGGLE, CMD_FILE_MENU, CMD_NEXT_DOC, CMD_PREV_DOC, CMD_OPEN_PDF,
  // shared services (services.h; handled by Frame / the start page)
  CMD_NEW_TEMPLATE = 240, CMD_OPTIONS, CMD_RECOVERY, CMD_PAGE_SETUP,
};

DocKind DetectKind(const std::wstring& path);  // by content signature, then by extension
HWND OpenWriter(const std::wstring& path);      // empty path => new document
HWND OpenSheet(const std::wstring& path);
HWND OpenSlides(const std::wstring& path);
HWND OpenPdf(const std::wstring& path);
bool OpenAny(const std::wstring& path, HWND owner = nullptr);
void ShowHome();
void CloseHome();  // destroys the start page (restart)
void ShowAbout(HWND owner);
void HandleCommonHelp(HWND h, int id);  // CMD_ABOUT / CMD_LICENSE
void OpenDialogAndRoute(HWND owner);
const wchar_t* AllFilesFilter();

// Headless conversion (CLI). Returns 0 on success.
int WriterConvert(const std::wstring& in, const std::wstring& out);
int SheetConvert(const std::wstring& in, const std::wstring& out);
int SlidesConvert(const std::wstring& in, const std::wstring& out);
int PdfConvert(const std::wstring& in, const std::wstring& out);
// Headless PDF editing: applies operations such as "rotate:1-3:90", "delete:2", "text:1:72:72:14:FF0000:Hello".
int PdfEdit(const std::wstring& in, const std::wstring& out, const std::vector<std::wstring>& ops);

// Message loop with per-window accelerators and modeless dialogs.
void SetWindowAccel(HWND top, HACCEL acc);
void SetModeless(HWND dlg);
int RunLoop();

// Builds the common "File" menu; module-specific items are appended by the caller.
HMENU BuildFileMenu(bool canSave);
HMENU BuildHelpMenu();
void AppendMenuStr(HMENU m, int id, const std::wstring& text, UINT flags = MF_STRING);
HACCEL CommonAccel(const std::vector<ACCEL>& extra);
// Asks "save changes?". Returns IDYES/IDNO/IDCANCEL.
int AskSave(HWND owner, const std::wstring& name);
void SetAppIcon(HWND h, int kind);  // kind: 0 app, 1 writer, 2 sheet, 3 slides, 4 pdf

}  // namespace qcsd
