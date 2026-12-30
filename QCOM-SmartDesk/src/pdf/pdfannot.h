// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// Real PDF annotations (ISO 32000 12.5) and AcroForm filling for the PDF editor.
// Annotations are written as annotation dictionaries with appearance streams (/AP), so other
// viewers (Edge, Acrobat, ...) show them and can edit them; existing annotations are read and
// listed. Form fields (text, check box, radio button, combo / list box) get their value set and
// appearance streams regenerated. Coordinates are display points (see pdfmarks.h).
#pragma once
#include "pdfmarks.h"

namespace qcsd {

enum class AnnotKind { Highlight, Underline, StrikeOut, Squiggly, Note, Ink, Square, Circle, FreeText, Other };

struct AnnotInfo {
  int num = 0;          // object number (0: direct dictionary, read only)
  int index = 0;        // position in the page /Annots array
  std::string subtype;  // PDF /Subtype
  AnnotKind kind = AnnotKind::Other;
  std::wstring contents, author, date;
  COLORREF color = RGB(255, 225, 0);
  bool hasColor = false;
  Gdiplus::RectF rect;                  // display points
  std::vector<Gdiplus::RectF> quads;    // text markup: one box per quadrilateral
  bool widget = false, link = false, hidden = false;
  bool editable = false;                // QCOM-SmartDesk can regenerate its appearance
};

// All annotations of a page except pop-ups.
std::vector<AnnotInfo> ListAnnots(pdf::Document& doc, const pdf::Page& pg);
bool HitAnnot(const AnnotInfo& a, float x, float y, float tol);

struct NewAnnot {
  AnnotKind kind = AnnotKind::Highlight;
  std::vector<Gdiplus::RectF> quads;                  // text markup (display)
  Gdiplus::RectF rect;                                // square / circle / free text / note position
  std::vector<std::vector<Gdiplus::PointF>> ink;      // ink strokes (display)
  COLORREF color = RGB(255, 225, 0);
  float width = 1.5f;                                 // border / stroke width
  float opacity = 1.0f;
  std::wstring text;                                  // /Contents (free text: the text shown)
  std::wstring font = L"Microsoft YaHei";             // free text
  float fontSize = 12;
  std::wstring author;
};

// Adds the annotation to the page (pg.dict is replaced) and returns its object number.
int AddAnnot(pdf::Document& doc, pdf::Page& pg, const NewAnnot& a);
bool DeleteAnnot(pdf::Document& doc, pdf::Page& pg, int num, int index);
bool MoveAnnot(pdf::Document& doc, const pdf::Page& pg, int num, float dx, float dy);
bool ResizeAnnot(pdf::Document& doc, const pdf::Page& pg, int num, const Gdiplus::RectF& displayRect);
bool SetAnnotContents(pdf::Document& doc, const pdf::Page& pg, int num, const std::wstring& text);
bool SetAnnotColor(pdf::Document& doc, const pdf::Page& pg, int num, COLORREF c);
// Free text: font, size and color as stored in /DS (defaults when absent).
void FreeTextStyle(pdf::Document& doc, int num, std::wstring& font, float& size, COLORREF& color);
// Draws the normal appearance of every visible comment (not links / form widgets) into the
// page content and removes those annotations.
int FlattenAnnots(pdf::Document& doc, pdf::Page& pg);
std::wstring AnnotKindName(const AnnotInfo& a);
std::wstring CurrentUserName();
std::string PdfDateNow();
std::wstring FormatPdfDate(const std::wstring& d);  // "D:20261204..." -> "2026-12-04 10:20"

// ---- forms ----
struct FormWidget {
  int num = 0;            // widget annotation object
  int page = -1;          // index into the page list given to ListFields
  Gdiplus::RectF rect;    // display points
  std::string onState;    // check box / radio: name of the "on" appearance state
};

struct FormField {
  int num = 0;            // terminal field object (may be the widget itself)
  std::wstring name;      // fully qualified name
  std::string type;       // Tx, Btn, Ch, Sig
  int flags = 0;
  std::wstring value;     // text / choice value, or the state name of a button
  std::vector<std::pair<std::wstring, std::wstring>> options;  // choice: (export value, display text)
  std::vector<FormWidget> widgets;
  float fontSize = 0;     // from /DA (0 = auto)
  COLORREF textColor = 0;
  int quadding = 0, maxLen = 0;
  bool IsCheck() const { return type == "Btn" && !(flags & (1 << 15)) && !(flags & (1 << 16)); }
  bool IsRadio() const { return type == "Btn" && (flags & (1 << 15)) && !(flags & (1 << 16)); }
  bool IsPush() const { return type == "Btn" && (flags & (1 << 16)); }
  bool IsCombo() const { return type == "Ch" && (flags & (1 << 17)); }
  bool IsList() const { return type == "Ch" && !(flags & (1 << 17)); }
  bool Multiline() const { return type == "Tx" && (flags & (1 << 12)); }
  bool Password() const { return type == "Tx" && (flags & (1 << 13)); }
  bool ReadOnly() const { return (flags & 1) != 0; }
};

std::vector<FormField> ListFields(pdf::Document& doc, const std::vector<pdf::Page>& pages);
// Sets the value (text / choice: the value; check box: "Off" or anything else = on; radio: the
// on-state name of the chosen widget) and regenerates the widgets' appearance streams.
bool SetFieldValue(pdf::Document& doc, const std::vector<pdf::Page>& pages, const FormField& f, const std::wstring& value);

}  // namespace qcsd
