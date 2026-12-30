// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// Editable PDF page marks (text, ink, shapes, highlight, white-out, images). They are drawn
// on screen with GDI+ and flattened into the page content stream when the PDF is saved.
// Coordinates are "display points": origin at the top-left of the displayed page, y down.
#pragma once
#include "../common/gfx.h"
#include "pdfdoc.h"

namespace qcsd {

struct PdfMark {
  enum Kind { Text, Ink, Highlight, Rect, Ellipse, Line, Arrow, Whiteout, Image };
  Kind kind = Text;
  float x = 0, y = 0, w = 0, h = 0;  // box; Line/Arrow go from (x,y) to (x+w,y+h)
  std::vector<std::vector<Gdiplus::PointF>> strokes;  // Ink
  std::wstring text, font = L"Microsoft YaHei";
  float size = 14;
  bool bold = false, italic = false;
  COLORREF color = RGB(0, 0, 0);
  float width = 2;  // line width in points
  std::shared_ptr<bytes> img;  // encoded image file (PNG/JPEG/...)
  int imgW = 0, imgH = 0;

  mutable std::shared_ptr<Gdiplus::Bitmap> bmp;  // decoded image cache (display only)

  Gdiplus::RectF Geo() const;     // geometric box (normalised)
  Gdiplus::RectF Bounds() const;  // includes stroke width
  bool Boxed() const { return kind != Ink && kind != Line && kind != Arrow; }
};

void LayoutTextMark(PdfMark& m);  // computes w/h of a text mark from its text and font
void DrawMark(Gdiplus::Graphics& g, const PdfMark& m);  // world units must be display points
bool HitMark(const PdfMark& m, float x, float y, float tol);
void OffsetMark(PdfMark& m, float dx, float dy);
// Scales a mark so that its Bounds() become 'r' (text: font size follows the height).
void ResizeMark(PdfMark& m, const Gdiplus::RectF& from, const Gdiplus::RectF& to);
// Appends the marks to the page content (vector paths, images as XObjects).
void FlattenMarks(pdf::Document& doc, pdf::Page& pg, const std::vector<PdfMark>& marks);
// Outline of a text mark as PDF path operators (m/l/c/h, display points, no paint operator).
std::string TextMarkPath(const PdfMark& m);
// Ascent of the mark's font as a fraction of the font size (baseline = y + ascent * size).
float TextMarkAscent(const PdfMark& m);
// True when the font family is installed.
bool FontInstalled(const std::wstring& family);

}  // namespace qcsd
