// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// Text extraction from page content streams: interprets the text operators (BT/ET, Tf, Tm,
// Td, TD, T*, Tc, Tw, Tz, TL, Ts, Tj, TJ, ', ") with the graphics state (q/Q/cm, form XObjects)
// and decodes strings through the font: ToUnicode CMaps, simple encodings (Standard, WinAnsi,
// MacRoman, Differences with glyph names), composite fonts (Identity-H/V, UCS-2/UTF-16 and
// legacy CJK CMaps, embedded CMaps) with their widths, so every glyph gets a position.
// Also search, selection and run helpers used by the viewer. Coordinates are "display points":
// origin at the top-left of the displayed (rotated) page, y down.
#pragma once
#include "pdfdoc.h"

namespace qcsd::pdf {

struct TextGlyph {
  std::wstring u;                       // Unicode text of the glyph (empty if unknown)
  float x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // box in display points
  float size = 0;                       // font size in display points
  float baseline = 0;                   // display y of the baseline (horizontal text)
  int run = -1;                         // index into PageText::runs
  bool space = false;                   // white-space glyph
  bool horizontal = true;
  int op = -1;                          // index into PageText::ops
};

// A text-showing operation of the page content (Tj, TJ, ', ").
struct TextOp {
  int part = -1;                 // content stream part (index in /Contents), -1 = not editable (form XObject)
  size_t start = 0, end = 0;     // byte range inside that part
  char kind = 'j';               // 'j' Tj, 'J' TJ, '\'' ', '"' "
  double tj = 0;                 // displacement of the whole operation as a TJ number
  double aw = 0, ac = 0;         // operands of "
  bool ok = true;                // displacement representable
};

// A sequence of glyphs on one baseline in one font and size (the unit of "edit text").
struct TextRun {
  std::string font;          // BaseFont without the subset prefix (e.g. "Calibri-Bold")
  bool bold = false, italic = false, serif = false, mono = false;
  float size = 0;            // display points
  uint32_t color = 0;        // 0xRRGGBB fill colour
  float x0 = 0, y0 = 0, x1 = 0, y1 = 0, baseline = 0;
  int first = 0, count = 0;  // glyph range
  bool horizontal = true;
};

struct TextRect { float x0, y0, x1, y1; };

struct PageText {
  std::vector<TextGlyph> glyphs;
  std::vector<TextRun> runs;
  std::wstring text;            // page text in content order with inferred spaces / line breaks
  std::vector<int> textGlyph;   // per character of text: glyph index (-1 = inferred)
  std::vector<int> glyphText;   // per glyph: index of its first character in text
  std::vector<TextOp> ops;
};

PageText ExtractText(Document& doc, const Page& pg);

// Case-insensitive (unless matchCase) search; white-space runs match any white space.
// Returns glyph ranges [first, last].
std::vector<std::pair<int, int>> FindText(const PageText& t, const std::wstring& needle, bool matchCase = false, bool wholeWord = false);
std::wstring RangeText(const PageText& t, int a, int b);              // text of glyphs a..b (any order)
std::vector<TextRect> RangeRects(const PageText& t, int a, int b);    // one rectangle per line part
int GlyphAt(const PageText& t, float x, float y, bool nearest);       // -1 if none
int RunAt(const PageText& t, float x, float y);                       // -1 if none
// Unicode value of a glyph name (Adobe Glyph List subset, uniXXXX, uXXXX[XX]); empty if unknown.
std::wstring GlyphNameToUnicode(const std::string& name);
// Width of text in Helvetica / Times / Courier (standard 14 metrics) in 1/1000 em, WinAnsi chars.
double StdFontWidth(const std::string& baseFont, wchar_t c);
// WinAnsiEncoding code of a Unicode character (0 if it has none).
int WinAnsiCode(wchar_t c);
// Removes the glyphs of the given runs from the page content: their text-showing operations are
// replaced by pure displacements (so following text keeps its position). pg.dict is replaced.
// Returns false (nothing changed) when a run comes from a form XObject or cannot be rewritten.
bool RemoveRuns(Document& doc, Page& pg, const PageText& t, const std::vector<int>& runs);

}  // namespace qcsd::pdf
