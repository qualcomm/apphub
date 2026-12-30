// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// Cross-module services: AutoSave + crash recovery, document templates, the Options dialog,
// string settings and the common print dialog with print preview / page setup.
//
// Modules opt in through optional Frame hooks (frame.h):
//   frame.saveCopy = [this](const std::wstring& p) { return WriteFileBytes(p, WriteDocx(CurrentDoc())); };
//   frame.adopt    = [this](const std::wstring& p, bool dirty) { path = p; modified = dirty; UpdateTitle(); };
//   frame.pages    = [this] { return std::unique_ptr<PageSource>(new RePages(this)); };   // print preview
//   frame.pageSetup = [this](PageSetupInfo* in, const PageSetupInfo* out) {...};          // File > Page Setup
#pragma once
#include "app.h"
#include "gfx.h"
#include <functional>
#include <memory>

namespace qcsd {

// ---- string settings (REG_SZ under HKCU\Software\QCOM-SmartDesk) ----
std::wstring UserName();  // Options > User name (default: Windows user display name)

// ---- AutoSave & crash recovery ----
// Recovery copies live in %LOCALAPPDATA%\QCOM-SmartDesk\Recovery as <session>_<n>.<ext> plus a
// <session>_<n>.qcsdr manifest (original path, title, kind, time). Each running session holds an
// open delete-on-close <session>.lock file, so files of sessions without a lock were left by a
// crash (or a killed process) and are offered for recovery at the next start.
std::wstring RecoveryDir();
void StartAutoSave();           // GUI start: creates the session lock and the timer ("AutoSaveMinutes", default 5, 0 = off)
void StopAutoSave();            // normal exit: removes this session's recovery files
void AutoSaveNow();             // writes a recovery copy of every modified document now
void AutoSaveForget(HWND doc);  // document closed normally: its recovery copy is deleted
int AutoSaveMinutes();
void SetAutoSaveMinutes(int minutes);
struct RecoveryItem { std::wstring file, manifest, original, title, time; DocKind kind = DocKind::Unknown; };
std::vector<RecoveryItem> PendingRecovery();     // left by crashed sessions
void ShowRecoveryDialog(HWND owner);             // Open / Save As / Delete; no-op when nothing is pending
HWND OpenRecovered(const RecoveryItem& it);      // opens the copy as the (modified) original document

// ---- templates ----
void ShowTemplateGallery(HWND owner, DocKind kind = DocKind::Unknown);  // built-in + user templates
HWND NewFromTemplate(DocKind kind, int builtinIndex);                   // opens a built-in template as an untitled document
HWND OpenAsUntitled(const std::wstring& file);                          // .dotx / .xltx / .potx (or any document) as a new untitled one
std::vector<std::wstring> BuiltinTemplateNames(DocKind kind);
bool WriteBuiltinTemplate(DocKind kind, int index, const std::wstring& path);  // native format (docx / xlsx / pptx)
std::wstring UserTemplateDir();                                          // %APPDATA%\QCOM-SmartDesk\Templates

// ---- Options ----
void ShowOptionsDialog(HWND owner);
int DefaultSaveFilterIndex(DocKind kind);  // 1-based filter index for the module's Save As dialog

// ---- printing ----
struct PageSetupInfo { int pageW = 11906, pageH = 16838, marL = 1440, marR = 1440, marT = 1440, marB = 1440; };  // twips
bool PrintDialogEx(HWND owner, PageSource& src, const std::wstring& title);  // printer, copies, range, orientation + live preview
void ShowPrintPreview(HWND owner, PageSource& src, const std::wstring& title);  // page navigation + zoom, Print button
bool PageSetupDialog(HWND owner, PageSetupInfo& ps);                          // paper size, orientation, margins

}  // namespace qcsd
