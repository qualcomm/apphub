// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// Page marks for the PDF editor: on-screen drawing (GDI+) and conversion to PDF content.
#include "pdfmarks.h"
#include <algorithm>
#include <cmath>

namespace qcsd {

using namespace Gdiplus;
using pdf::Num;
using pdf::P;

namespace {

std::unique_ptr<FontFamily> Family(const std::wstring& name) {
  for (const wchar_t* n : {name.c_str(), L"Microsoft YaHei", L"Arial"}) {
    auto f = std::make_unique<FontFamily>(n);
    if (f->GetLastStatus() == Ok) return f;
  }
  return std::make_unique<FontFamily>(L"Arial");
}

int Style(const FontFamily& f, bool bold, bool italic = false) {
  int s = FontStyleRegular;
  if (bold && f.IsStyleAvailable(FontStyleBold)) s |= FontStyleBold;
  if (italic && f.IsStyleAvailable(s | FontStyleItalic)) s |= FontStyleItalic;
  return s;
}

std::wstring Lines(const std::wstring& s) {
  std::wstring o;
  for (size_t i = 0; i < s.size(); i++) {
    if (s[i] == L'\r') { o += L'\n'; if (i + 1 < s.size() && s[i + 1] == L'\n') i++; }
    else o += s[i];
  }
  return o;
}

void TextFormat(StringFormat& f) {
  f.SetFormatFlags(f.GetFormatFlags() | StringFormatFlagsMeasureTrailingSpaces | StringFormatFlagsNoClip);
}

void TextPath(GraphicsPath& path, const PdfMark& m) {
  auto fam = Family(m.font);
  StringFormat fmt(StringFormat::GenericTypographic());
  TextFormat(fmt);
  std::wstring t = Lines(m.text);
  path.AddString(t.c_str(), (INT)t.size(), fam.get(), Style(*fam, m.bold, m.italic), m.size, PointF(m.x, m.y), &fmt);
}

Color GColor(COLORREF c, BYTE a = 255) { return Color(a, GetRValue(c), GetGValue(c), GetBValue(c)); }

std::string PdfColor(COLORREF c, bool stroke) {
  return Num(GetRValue(c) / 255.0) + " " + Num(GetGValue(c) / 255.0) + " " + Num(GetBValue(c) / 255.0) + (stroke ? " RG\n" : " rg\n");
}

std::string Pt(float x, float y) { return Num(x, 2) + " " + Num(y, 2); }

float SegDist(PointF p, PointF a, PointF b) {
  float dx = b.X - a.X, dy = b.Y - a.Y;
  float l2 = dx * dx + dy * dy;
  float t = l2 > 0 ? std::clamp(((p.X - a.X) * dx + (p.Y - a.Y) * dy) / l2, 0.0f, 1.0f) : 0;
  float ex = a.X + t * dx - p.X, ey = a.Y + t * dy - p.Y;
  return std::sqrt(ex * ex + ey * ey);
}

// Arrow geometry: shaft end and head triangle.
void ArrowGeo(const PdfMark& m, PointF& s, PointF& base, PointF head[3]) {
  s = PointF(m.x, m.y);
  PointF e(m.x + m.w, m.y + m.h);
  float len = std::sqrt(m.w * m.w + m.h * m.h);
  float L = std::max(6.0f, m.width * 4), hw = L * 0.45f;
  float ux = len > 0 ? m.w / len : 1, uy = len > 0 ? m.h / len : 0;
  if (L > len) L = len;
  base = PointF(e.X - ux * L, e.Y - uy * L);
  head[0] = e;
  head[1] = PointF(base.X - uy * hw, base.Y + ux * hw);
  head[2] = PointF(base.X + uy * hw, base.Y - ux * hw);
}

std::string EllipsePath(float x, float y, float w, float h) {
  const float k = 0.5523f;
  float cx = x + w / 2, cy = y + h / 2, rx = w / 2, ry = h / 2;
  std::string s = Pt(cx + rx, cy) + " m\n";
  s += Pt(cx + rx, cy + ry * k) + " " + Pt(cx + rx * k, cy + ry) + " " + Pt(cx, cy + ry) + " c\n";
  s += Pt(cx - rx * k, cy + ry) + " " + Pt(cx - rx, cy + ry * k) + " " + Pt(cx - rx, cy) + " c\n";
  s += Pt(cx - rx, cy - ry * k) + " " + Pt(cx - rx * k, cy - ry) + " " + Pt(cx, cy - ry) + " c\n";
  s += Pt(cx + rx * k, cy - ry) + " " + Pt(cx + rx, cy - ry * k) + " " + Pt(cx + rx, cy) + " c\nh\n";
  return s;
}

bool JpegInfo(const bytes& d, int& w, int& h, int& comps) {
  size_t p = 2;
  if (d.size() < 4 || d[0] != 0xFF || d[1] != 0xD8) return false;
  while (p + 4 <= d.size()) {
    if (d[p] != 0xFF) { p++; continue; }
    uint8_t mk = d[p + 1];
    if (mk == 0xD8 || mk == 0x01 || (mk >= 0xD0 && mk <= 0xD7) || mk == 0xFF) { p += mk == 0xFF ? 1 : 2; continue; }
    size_t len = ((size_t)d[p + 2] << 8) | d[p + 3];
    if ((mk >= 0xC0 && mk <= 0xC3) || (mk >= 0xC5 && mk <= 0xC7) || (mk >= 0xC9 && mk <= 0xCB) || (mk >= 0xCD && mk <= 0xCF)) {
      if (p + 9 >= d.size()) return false;
      h = (d[p + 5] << 8) | d[p + 6];
      w = (d[p + 7] << 8) | d[p + 8];
      comps = d[p + 9];
      return w > 0 && h > 0;
    }
    p += 2 + len;
  }
  return false;
}

P ImageXObject(pdf::Document& doc, const PdfMark& m) {
  const bytes& data = *m.img;
  int w, h, comps;
  if (SniffImageExt(data) == "jpeg" && JpegInfo(data, w, h, comps) && (comps == 1 || comps == 3)) {
    P s = pdf::MakeStream(std::string((const char*)data.data(), data.size()));
    s->Set("Type", pdf::MakeName("XObject"));
    s->Set("Subtype", pdf::MakeName("Image"));
    s->Set("Width", pdf::MakeInt(w));
    s->Set("Height", pdf::MakeInt(h));
    s->Set("ColorSpace", pdf::MakeName(comps == 1 ? "DeviceGray" : "DeviceRGB"));
    s->Set("BitsPerComponent", pdf::MakeInt(8));
    s->Set("Filter", pdf::MakeName("DCTDecode"));
    return s;
  }
  auto src = LoadImageBytes(data);
  if (!src) return nullptr;
  w = (int)src->GetWidth();
  h = (int)src->GetHeight();
  const int maxSide = 2400;
  if (std::max(w, h) > maxSide) { double k = (double)maxSide / std::max(w, h); w = std::max(1, (int)(w * k)); h = std::max(1, (int)(h * k)); }
  Bitmap bmp(w, h, PixelFormat32bppARGB);
  {
    Graphics g(&bmp);
    g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.Clear(Color(0, 0, 0, 0));
    g.DrawImage(src.get(), 0, 0, w, h);
  }
  BitmapData bd;
  Gdiplus::Rect r(0, 0, w, h);
  if (bmp.LockBits(&r, ImageLockModeRead, PixelFormat32bppARGB, &bd) != Ok) return nullptr;
  std::string rgb, alpha;
  rgb.reserve((size_t)w * h * 3);
  alpha.reserve((size_t)w * h);
  bool hasAlpha = false;
  for (int y = 0; y < h; y++) {
    const uint8_t* row = (const uint8_t*)bd.Scan0 + (ptrdiff_t)y * bd.Stride;
    for (int x = 0; x < w; x++) {
      const uint8_t* px = row + x * 4;
      rgb += (char)px[2]; rgb += (char)px[1]; rgb += (char)px[0];
      alpha += (char)px[3];
      if (px[3] != 255) hasAlpha = true;
    }
  }
  bmp.UnlockBits(&bd);
  auto dict = [&](P s, const char* cs) {
    s->Set("Type", pdf::MakeName("XObject"));
    s->Set("Subtype", pdf::MakeName("Image"));
    s->Set("Width", pdf::MakeInt(w));
    s->Set("Height", pdf::MakeInt(h));
    s->Set("ColorSpace", pdf::MakeName(cs));
    s->Set("BitsPerComponent", pdf::MakeInt(8));
  };
  P s = pdf::MakeFlateStream(rgb);
  dict(s, "DeviceRGB");
  if (hasAlpha) {
    P a = pdf::MakeFlateStream(alpha);
    dict(a, "DeviceGray");
    s->Set("SMask", doc.Ref(a));
  }
  return s;
}

}  // namespace

RectF PdfMark::Geo() const {
  if (kind == Ink) {
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (auto& s : strokes) for (auto& p : s) { x0 = std::min(x0, p.X); y0 = std::min(y0, p.Y); x1 = std::max(x1, p.X); y1 = std::max(y1, p.Y); }
    if (x0 > x1) return RectF(0, 0, 0, 0);
    return RectF(x0, y0, x1 - x0, y1 - y0);
  }
  float X = w < 0 ? x + w : x, Y = h < 0 ? y + h : y;
  return RectF(X, Y, std::fabs(w), std::fabs(h));
}

RectF PdfMark::Bounds() const {
  RectF r = Geo();
  float m = 0;
  if (kind == Ink || kind == Line || kind == Rect || kind == Ellipse) m = width / 2 + 1;
  if (kind == Arrow) m = std::max(6.0f, width * 4) * 0.5f + width / 2 + 1;
  r.Inflate(m, m);
  return r;
}

void LayoutTextMark(PdfMark& m) {
  if (m.text.empty()) { m.w = m.size * 0.6f; m.h = m.size * 1.3f; return; }
  Bitmap b(1, 1, PixelFormat32bppARGB);
  Graphics g(&b);
  g.SetPageUnit(UnitPixel);
  auto fam = Family(m.font);
  Font f(fam.get(), m.size, Style(*fam, m.bold, m.italic), UnitPixel);
  StringFormat fmt(StringFormat::GenericTypographic());
  TextFormat(fmt);
  std::wstring t = Lines(m.text);
  RectF out;
  g.MeasureString(t.c_str(), (INT)t.size(), &f, PointF(0, 0), &fmt, &out);
  m.w = std::max(out.Width, m.size * 0.6f);
  m.h = std::max(out.Height, m.size * 1.2f);
}

void DrawMark(Graphics& g, const PdfMark& m) {
  Color c = GColor(m.color);
  Pen pen(c, m.width);
  pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
  pen.SetLineJoin(LineJoinRound);
  RectF r = m.Geo();
  switch (m.kind) {
    case PdfMark::Text: {
      GraphicsPath path;
      TextPath(path, m);
      SolidBrush b(c);
      g.FillPath(&b, &path);
      break;
    }
    case PdfMark::Ink:
      for (auto& s : m.strokes) {
        if (s.size() == 1) { SolidBrush b(c); g.FillEllipse(&b, s[0].X - m.width / 2, s[0].Y - m.width / 2, m.width, m.width); }
        else if (s.size() > 1) g.DrawLines(&pen, s.data(), (INT)s.size());
      }
      break;
    case PdfMark::Highlight: { SolidBrush b(GColor(m.color, 102)); g.FillRectangle(&b, r); break; }
    case PdfMark::Rect: { Pen p2(c, m.width); p2.SetLineJoin(LineJoinMiter); g.DrawRectangle(&p2, r); break; }
    case PdfMark::Ellipse: g.DrawEllipse(&pen, r); break;
    case PdfMark::Line: g.DrawLine(&pen, m.x, m.y, m.x + m.w, m.y + m.h); break;
    case PdfMark::Arrow: {
      PointF s, base, head[3];
      ArrowGeo(m, s, base, head);
      Pen p2(c, m.width);
      p2.SetStartCap(LineCapRound);
      g.DrawLine(&p2, s, base);
      SolidBrush b(c);
      g.FillPolygon(&b, head, 3);
      break;
    }
    case PdfMark::Whiteout: { SolidBrush b(Color(255, 255, 255, 255)); g.FillRectangle(&b, r); break; }
    case PdfMark::Image:
      if (!m.bmp && m.img) m.bmp = std::shared_ptr<Bitmap>(LoadImageBytes(*m.img).release());
      if (m.bmp) {
        g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        g.DrawImage(m.bmp.get(), r);
      }
      break;
  }
}

bool HitMark(const PdfMark& m, float x, float y, float tol) {
  PointF p(x, y);
  switch (m.kind) {
    case PdfMark::Ink:
      for (auto& s : m.strokes) {
        if (s.size() == 1 && SegDist(p, s[0], s[0]) <= tol + m.width / 2) return true;
        for (size_t i = 1; i < s.size(); i++) if (SegDist(p, s[i - 1], s[i]) <= tol + m.width / 2) return true;
      }
      return false;
    case PdfMark::Line: case PdfMark::Arrow:
      return SegDist(p, PointF(m.x, m.y), PointF(m.x + m.w, m.y + m.h)) <= tol + m.width / 2 + (m.kind == PdfMark::Arrow ? 3 : 0);
    default: {
      RectF r = m.Bounds();
      r.Inflate(tol, tol);
      return r.Contains(p);
    }
  }
}

void OffsetMark(PdfMark& m, float dx, float dy) {
  m.x += dx;
  m.y += dy;
  for (auto& s : m.strokes) for (auto& p : s) { p.X += dx; p.Y += dy; }
}

void ResizeMark(PdfMark& m, const RectF& from, const RectF& to) {
  float sx = from.Width > 0.01f ? to.Width / from.Width : 1, sy = from.Height > 0.01f ? to.Height / from.Height : 1;
  auto map = [&](float& x, float& y) { x = to.X + (x - from.X) * sx; y = to.Y + (y - from.Y) * sy; };
  if (m.kind == PdfMark::Text) {
    m.size = std::clamp(m.size * sy, 4.0f, 400.0f);
    m.x = to.X;
    m.y = to.Y;
    LayoutTextMark(m);
    return;
  }
  if (m.kind == PdfMark::Ink) { for (auto& s : m.strokes) for (auto& p : s) map(p.X, p.Y); return; }
  float x2 = m.x + m.w, y2 = m.y + m.h;
  map(m.x, m.y);
  map(x2, y2);
  m.w = x2 - m.x;
  m.h = y2 - m.y;
}

std::string TextMarkPath(const PdfMark& m) {
  GraphicsPath path;
  TextPath(path, m);
  INT n = path.GetPointCount();
  if (n <= 0) return std::string();
  std::vector<PointF> pts(n);
  std::vector<BYTE> types(n);
  path.GetPathPoints(pts.data(), n);
  path.GetPathTypes(types.data(), n);
  std::string c;
  for (INT i = 0; i < n; i++) {
    int t = types[i] & PathPointTypePathTypeMask;
    if (t == PathPointTypeStart) c += Pt(pts[i].X, pts[i].Y) + " m\n";
    else if (t == PathPointTypeLine) c += Pt(pts[i].X, pts[i].Y) + " l\n";
    else if (t == PathPointTypeBezier && i + 2 < n) {
      c += Pt(pts[i].X, pts[i].Y) + " " + Pt(pts[i + 1].X, pts[i + 1].Y) + " " + Pt(pts[i + 2].X, pts[i + 2].Y) + " c\n";
      i += 2;
    }
    if (types[i] & PathPointTypeCloseSubpath) c += "h\n";
  }
  return c;
}

float TextMarkAscent(const PdfMark& m) {
  auto fam = Family(m.font);
  int st = Style(*fam, m.bold, m.italic);
  UINT16 em = fam->GetEmHeight(st);
  return em ? (float)fam->GetCellAscent(st) / em : 0.9f;
}

bool FontInstalled(const std::wstring& family) {
  FontFamily f(family.c_str());
  return f.GetLastStatus() == Ok;
}

void FlattenMarks(pdf::Document& doc, pdf::Page& pg, const std::vector<PdfMark>& marks) {
  if (marks.empty()) return;
  std::string c = "q\n" + doc.DisplayMatrix(pg);
  std::vector<std::pair<std::string, std::pair<std::string, P>>> res;
  std::string gsName;
  for (auto& m : marks) {
    RectF r = m.Geo();
    std::string rect = Pt(r.X, r.Y) + " " + Num(r.Width, 2) + " " + Num(r.Height, 2) + " re\n";
    std::string lw = Num(m.width, 2) + " w\n";
    switch (m.kind) {
      case PdfMark::Text: {
        if (Trim(m.text).empty()) break;
        std::string path = TextMarkPath(m);
        if (path.empty()) break;
        c += "q\n" + PdfColor(m.color, false) + path + "f\nQ\n";
        break;
      }
      case PdfMark::Ink:
        c += "q\n" + PdfColor(m.color, true) + lw + "1 J 1 j\n";
        for (auto& s : m.strokes) {
          if (s.empty()) continue;
          c += Pt(s[0].X, s[0].Y) + " m\n";
          if (s.size() == 1) c += Pt(s[0].X + 0.01f, s[0].Y) + " l\n";
          for (size_t i = 1; i < s.size(); i++) c += Pt(s[i].X, s[i].Y) + " l\n";
          c += "S\n";
        }
        c += "Q\n";
        break;
      case PdfMark::Highlight: {
        if (gsName.empty()) {
          gsName = doc.NewResName(pg, "ExtGState", "QcsdGs");
          P gs = pdf::MakeDict();
          gs->Set("Type", pdf::MakeName("ExtGState"));
          gs->Set("ca", pdf::MakeReal(0.4));
          gs->Set("CA", pdf::MakeReal(0.4));
          gs->Set("BM", pdf::MakeName("Multiply"));
          res.push_back({"ExtGState", {gsName, gs}});
        }
        c += "q\n/" + gsName + " gs\n" + PdfColor(m.color, false) + rect + "f\nQ\n";
        break;
      }
      case PdfMark::Rect: c += "q\n" + PdfColor(m.color, true) + lw + rect + "S\nQ\n"; break;
      case PdfMark::Ellipse: c += "q\n" + PdfColor(m.color, true) + lw + EllipsePath(r.X, r.Y, r.Width, r.Height) + "S\nQ\n"; break;
      case PdfMark::Line: c += "q\n" + PdfColor(m.color, true) + lw + "1 J\n" + Pt(m.x, m.y) + " m\n" + Pt(m.x + m.w, m.y + m.h) + " l\nS\nQ\n"; break;
      case PdfMark::Arrow: {
        PointF s, base, head[3];
        ArrowGeo(m, s, base, head);
        c += "q\n" + PdfColor(m.color, true) + PdfColor(m.color, false) + lw + "1 J\n" + Pt(s.X, s.Y) + " m\n" + Pt(base.X, base.Y) + " l\nS\n";
        c += Pt(head[0].X, head[0].Y) + " m\n" + Pt(head[1].X, head[1].Y) + " l\n" + Pt(head[2].X, head[2].Y) + " l\nh\nf\nQ\n";
        break;
      }
      case PdfMark::Whiteout: c += "q\n1 1 1 rg\n" + rect + "f\nQ\n"; break;
      case PdfMark::Image: {
        if (!m.img || r.Width <= 0 || r.Height <= 0) break;
        P x = ImageXObject(doc, m);
        if (!x) break;
        std::string name = doc.NewResName(pg, "XObject", "QcsdIm");
        res.push_back({"XObject", {name, doc.Ref(x)}});
        c += "q\n" + Num(r.Width, 2) + " 0 0 " + Num(-r.Height, 2) + " " + Pt(r.X, r.Y + r.Height) + " cm\n/" + name + " Do\nQ\n";
        break;
      }
    }
  }
  c += "Q\n";
  doc.AppendContent(pg, c, res);
}

}  // namespace qcsd
