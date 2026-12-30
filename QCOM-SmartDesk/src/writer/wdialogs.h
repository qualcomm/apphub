// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// Writer dialogs (modal, built from plain Win32 controls): header/footer editor, paragraph
// settings, rich-text note/comment editor; plus RichEdit helpers shared with the main window.
#pragma once
#include "docmodel.h"
#include <richedit.h>

namespace qcsd {

// ---- RichEdit helpers ----
void ReStreamIn(HWND re, const std::string& rtf, UINT fmt);
std::string ReStreamOut(HWND re, UINT fmt);
std::wstring ReText(HWND re, bool raw);  // GT_RAWTEXT keeps cp-aligned indices
// Inserts a friendly-name link ("qcsd:...") with the given visible text at the selection, using
// the character format of the insertion point (plus superscript when sup). Returns the cp
// range of the inserted link text (start of the hidden instruction .. end of the result).
CHARRANGE ReInsertLink(HWND re, const std::wstring& link, const std::wstring& text, bool sup, int shade = -1);
// Paragraphs of a RichEdit (header/footer/note editors) and the reverse.
std::vector<Para> ReGetParas(HWND re);
void ReSetParas(HWND re, const Doc& settings, const std::vector<Para>& ps);
bool ParasEmpty(const std::vector<Para>& ps);

// ---- dialogs ----
// Edits headers/footers (default + first page), "different first page" and the distances.
bool HeaderFooterDialog(HWND owner, Doc& settings, bool startInFooter);

struct ParaDlg {
  int align = 0;                 // 0 left 1 center 2 right 3 justify
  int left = 0, right = 0, first = 0;   // twips (first < 0 = hanging)
  int before = 0, after = 0;     // twips
  int line = 240;                // 240 = single, 360 = 1.5 ...
};
bool ParagraphDialog(HWND owner, ParaDlg& d);

// Rich text editor for a footnote or comment body.
bool NoteDialog(HWND owner, const std::wstring& title, const std::wstring& prompt, const Doc& settings, std::vector<Para>& paras);

struct ColumnsDlg { int cols = 1; int space = 720; };
bool ColumnsDialog(HWND owner, ColumnsDlg& d);

}  // namespace qcsd
