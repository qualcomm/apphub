// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// Slide renderer: GDI+ for geometry and pictures, GDI for text (ClearType, printer friendly).
#include "slides.h"
#include "../common/gfx.h"
#include <map>
#include <memory>
#include <cmath>
#include <algorithm>

namespace qcsd {
namespace sl {

int FontPx(int size, double sc) { return std::max(1, (int)(size / 100.0 * 12700 * sc + 0.5)); }

// ---------------------------------------------------------------- presets
namespace {
struct PresetEntry { Kind k; const char* name; };
const PresetEntry kPresets[] = {
    {Kind::Rect, "rect"}, {Kind::RoundRect, "roundRect"}, {Kind::Ellipse, "ellipse"}, {Kind::Triangle, "triangle"}, {Kind::Arrow, "rightArrow"},
    {Kind::Line, "line"}, {Kind::Diamond, "diamond"}, {Kind::Pentagon, "pentagon"}, {Kind::Hexagon, "hexagon"}, {Kind::Octagon, "octagon"},
    {Kind::Star5, "star5"}, {Kind::Star4, "star4"}, {Kind::Chevron, "chevron"}, {Kind::HomePlate, "homePlate"}, {Kind::Parallelogram, "parallelogram"},
    {Kind::Trapezoid, "trapezoid"}, {Kind::RtTriangle, "rtTriangle"}, {Kind::LeftArrow, "leftArrow"}, {Kind::UpArrow, "upArrow"},
    {Kind::DownArrow, "downArrow"}, {Kind::LeftRightArrow, "leftRightArrow"}, {Kind::Plus, "plus"}, {Kind::Heart, "heart"},
    {Kind::WedgeRect, "wedgeRectCallout"}, {Kind::WedgeRoundRect, "wedgeRoundRectCallout"}, {Kind::WedgeEllipse, "wedgeEllipseCallout"}, {Kind::Cloud, "cloud"},
};
}  // namespace

const char* PresetName(Kind k) {
  for (auto& p : kPresets) if (p.k == k) return p.name;
  return "rect";
}
Kind PresetKind(const std::string& prst) {
  for (auto& p : kPresets) if (prst == p.name) return p.k;
  if (prst == "straightConnector1" || prst == "bentConnector3" || prst == "curvedConnector3") return Kind::Line;
  if (prst == "flowChartProcess") return Kind::Rect;
  if (prst == "flowChartAlternateProcess") return Kind::RoundRect;
  if (prst == "flowChartDecision") return Kind::Diamond;
  if (prst == "flowChartConnector") return Kind::Ellipse;
  if (prst == "cloudCallout") return Kind::Cloud;
  return Kind::Rect;
}
bool IsGeometry(Kind k) { return k != Kind::Text && k != Kind::Line && k != Kind::Picture && k != Kind::Table && k != Kind::Group; }
int DefaultTransitionMs(int type) { return type == TR_FADE ? 700 : type == TR_ZOOM ? 500 : type == TR_CUT || type == TR_NONE ? 0 : 1000; }

namespace {

Gdiplus::Bitmap* CachedImage(const bytes& data) {
  static std::map<std::pair<size_t, uint32_t>, std::unique_ptr<Gdiplus::Bitmap>> cache;
  uint32_t h = 2166136261u;
  size_t step = std::max<size_t>(1, data.size() / 256);
  for (size_t i = 0; i < data.size(); i += step) h = (h ^ data[i]) * 16777619u;
  auto key = std::make_pair(data.size(), h);
  auto it = cache.find(key);
  if (it != cache.end()) return it->second.get();
  if (cache.size() > 200) cache.clear();
  auto bmp = LoadImageBytes(data);
  Gdiplus::Bitmap* raw = bmp.get();
  cache[key] = std::move(bmp);
  return raw;
}

bool IsCjk(wchar_t c) { return (c >= 0x2E80 && c <= 0x9FFF) || (c >= 0xAC00 && c <= 0xD7AF) || (c >= 0xF900 && c <= 0xFAFF) || (c >= 0xFF00 && c <= 0xFFEF) || (c >= 0x3000 && c <= 0x303F); }

struct Frag { std::wstring text; HFONT font; COLORREF color; int ascent, descent, width; bool br; };

struct FontCache {
  std::map<std::wstring, std::pair<HFONT, TEXTMETRICW>> m;
  HDC dc;
  ~FontCache() { for (auto& kv : m) DeleteObject(kv.second.first); }
  HFONT Get(const std::wstring& face, int px, bool b, bool i, bool u, TEXTMETRICW* tm) {
    std::wstring key = Fmt(L"%s|%d|%d%d%d", face.c_str(), px, b, i, u);
    auto it = m.find(key);
    if (it == m.end()) {
      HFONT f = CreateFontW(-px, 0, 0, 0, b ? FW_BOLD : FW_NORMAL, i, u, 0, DEFAULT_CHARSET, OUT_TT_PRECIS, 0, CLEARTYPE_QUALITY, 0, face.c_str());
      HGDIOBJ o = SelectObject(dc, f);
      TEXTMETRICW t;
      GetTextMetricsW(dc, &t);
      SelectObject(dc, o);
      it = m.emplace(key, std::make_pair(f, t)).first;
    }
    if (tm) *tm = it->second.second;
    return it->second.first;
  }
};

// Lays out (and optionally draws) the text of a shape into box. Returns the text height in pixels.
int DrawText(HDC dc, const Deck& d, const Shape& sh, const RECT& box, double sc, bool hints, bool draw = true) {
  int insL = (int)(91440 * sc), insT = (int)(45720 * sc);
  RECT trc = {box.left + insL, box.top + insT, box.right - insL, box.bottom - insT};
  int availW = std::max(1L, trc.right - trc.left);
  FontCache fc;
  fc.dc = dc;
  bool title = sh.phType == 1 || sh.phType == 3;
  std::wstring defFace = title ? d.majorFont : d.minorFont;
  struct Line { std::vector<Frag> frags; int width = 0, ascent = 0, descent = 0, align = 0, indent = 0; std::wstring bullet; HFONT bfont = nullptr; COLORREF bcolor = 0; };
  std::vector<Line> lines;
  bool showHint = hints && !sh.HasText() && (sh.phType != 0 || sh.kind == Kind::Text);
  std::vector<TextPara> paras = sh.paras;
  if (showHint) {
    paras.clear();
    TextPara p;
    p.align = (sh.phType == 3 || sh.phType == 4) ? 1 : 0;
    TextRun r;
    r.text = sh.phType == 1 || sh.phType == 3 ? tr(L"Click to add title", L"单击此处添加标题") : sh.phType == 4 ? tr(L"Click to add subtitle", L"单击此处添加副标题") : sh.phType == 2 ? tr(L"Click to add text", L"单击此处添加文本") : tr(L"Text", L"文本");
    r.color = RGB(150, 150, 150);
    p.runs.push_back(r);
    paras.push_back(p);
  }
  for (auto& p : paras) {
    int indent = (int)(p.level * 457200 * sc) + (p.bullet ? (int)(285750 * sc) : 0);
    Line cur;
    cur.align = p.align;
    cur.indent = indent;
    int firstSize = sh.defSize;
    for (auto& r : p.runs) if (r.size) { firstSize = r.size; break; }
    if (p.bullet) {
      TEXTMETRICW tm;
      cur.bfont = fc.Get(L"Arial", FontPx((int)(firstSize * sh.fontScale), sc), false, false, false, &tm);
      cur.bullet = L"\u2022";
      int c0 = p.runs.empty() || p.runs[0].color < 0 ? sh.defColor : p.runs[0].color;
      cur.bcolor = (COLORREF)c0;
    }
    auto pushLine = [&]() {
      if (cur.ascent == 0) {
        TEXTMETRICW tm;
        fc.Get(defFace, FontPx((int)(firstSize * sh.fontScale), sc), false, false, false, &tm);
        cur.ascent = tm.tmAscent;
        cur.descent = tm.tmDescent;
      }
      lines.push_back(cur);
      Line n;
      n.align = p.align;
      n.indent = indent;
      cur = n;
    };
    for (auto& r : p.runs) {
      int size = (int)((r.size ? r.size : sh.defSize) * sh.fontScale);
      TEXTMETRICW tm;
      HFONT f = fc.Get(r.font.empty() ? defFace : r.font, FontPx(size, sc), r.b, r.i, r.u, &tm);
      COLORREF col = (COLORREF)(r.color >= 0 ? r.color : sh.defColor);
      HGDIOBJ of = SelectObject(dc, f);
      size_t i = 0;
      const std::wstring& t = r.text;
      while (i < t.size()) {
        std::wstring tok;
        if (t[i] == L'\v' || t[i] == L'\n') { pushLine(); i++; continue; }
        if (IsCjk(t[i])) { tok = t[i++]; while (i < t.size() && (t[i] == L'\uFF0C' || t[i] == L'\u3002' || t[i] == L',' || t[i] == L'.')) tok += t[i++]; }
        else {
          while (i < t.size() && t[i] != L' ' && t[i] != L'\v' && t[i] != L'\n' && !IsCjk(t[i])) tok += t[i++];
          while (i < t.size() && t[i] == L' ') tok += t[i++];
        }
        SIZE sz;
        GetTextExtentPoint32W(dc, tok.c_str(), (int)tok.size(), &sz);
        int lineAvail = availW - cur.indent;
        if (cur.width + sz.cx > lineAvail && !cur.frags.empty()) {
          std::wstring trimmed = tok;
          while (!trimmed.empty() && trimmed.back() == L' ') trimmed.pop_back();
          SIZE ts;
          GetTextExtentPoint32W(dc, trimmed.c_str(), (int)trimmed.size(), &ts);
          if (cur.width + ts.cx > lineAvail) pushLine();
        }
        if (sz.cx > availW - cur.indent && cur.frags.empty()) {
          std::wstring part;
          for (wchar_t ch : tok) {
            SIZE ps;
            std::wstring tryp = part + ch;
            GetTextExtentPoint32W(dc, tryp.c_str(), (int)tryp.size(), &ps);
            if (ps.cx > availW - cur.indent && !part.empty()) {
              SIZE s2;
              GetTextExtentPoint32W(dc, part.c_str(), (int)part.size(), &s2);
              cur.frags.push_back({part, f, col, tm.tmAscent, tm.tmDescent, s2.cx, false});
              cur.width += s2.cx;
              cur.ascent = std::max<int>(cur.ascent, tm.tmAscent);
              cur.descent = std::max<int>(cur.descent, tm.tmDescent);
              pushLine();
              part.clear();
            }
            part += ch;
          }
          tok = part;
          GetTextExtentPoint32W(dc, tok.c_str(), (int)tok.size(), &sz);
        }
        cur.frags.push_back({tok, f, col, tm.tmAscent, tm.tmDescent, sz.cx, false});
        cur.width += sz.cx;
        cur.ascent = std::max<int>(cur.ascent, tm.tmAscent);
        cur.descent = std::max<int>(cur.descent, tm.tmDescent);
      }
      if (t.empty() && cur.ascent == 0) { cur.ascent = tm.tmAscent; cur.descent = tm.tmDescent; }
      SelectObject(dc, of);
    }
    pushLine();
  }
  int total = 0;
  for (auto& l : lines) total += (int)((l.ascent + l.descent) * 1.12);
  if (!draw) return total + 2 * insT;
  int y = trc.top;
  if (sh.anchor == 1) y = trc.top + ((trc.bottom - trc.top) - total) / 2;
  else if (sh.anchor == 2) y = trc.bottom - total;
  SetBkMode(dc, TRANSPARENT);
  UINT oldAlign = SetTextAlign(dc, TA_BASELINE | TA_LEFT);
  for (auto& l : lines) {
    int lh = (int)((l.ascent + l.descent) * 1.12);
    int base = y + (int)(l.ascent * 1.06);
    int w = l.width;
    if (!l.frags.empty() && !l.frags.back().text.empty() && l.frags.back().text.back() == L' ') {
      Frag& f = l.frags.back();
      HGDIOBJ o = SelectObject(dc, f.font);
      std::wstring tt = f.text;
      while (!tt.empty() && tt.back() == L' ') tt.pop_back();
      SIZE s;
      GetTextExtentPoint32W(dc, tt.c_str(), (int)tt.size(), &s);
      SelectObject(dc, o);
      w -= f.width - s.cx;
    }
    int x = trc.left + l.indent;
    int span = availW - l.indent;
    if (l.align == 1) x += (span - w) / 2;
    else if (l.align == 2) x += span - w;
    if (!l.bullet.empty()) {
      HGDIOBJ o = SelectObject(dc, l.bfont);
      SetTextColor(dc, l.bcolor);
      TextOutW(dc, trc.left + l.indent - (int)(285750 * sc), base, l.bullet.c_str(), 1);
      SelectObject(dc, o);
    }
    for (auto& f : l.frags) {
      HGDIOBJ o = SelectObject(dc, f.font);
      SetTextColor(dc, f.color);
      TextOutW(dc, x, base, f.text.c_str(), (int)f.text.size());
      SelectObject(dc, o);
      x += f.width;
    }
    y += lh;
  }
  SetTextAlign(dc, oldAlign);
  return total + 2 * insT;
}

// ---------------------------------------------------------------- geometry
using Gdiplus::PointF;
using Gdiplus::REAL;

int Adj(const Shape& sh, int i, int def) { return i < (int)sh.adj.size() ? sh.adj[i].second : def; }

void Poly(Gdiplus::GraphicsPath& p, const Gdiplus::RectF& r, std::initializer_list<std::pair<double, double>> pts) {
  std::vector<PointF> v;
  for (auto& q : pts) v.push_back(PointF((REAL)(r.X + q.first * r.Width), (REAL)(r.Y + q.second * r.Height)));
  p.AddPolygon(v.data(), (int)v.size());
}

void AbsPoly(Gdiplus::GraphicsPath& p, const std::vector<PointF>& v) { p.AddPolygon(v.data(), (int)v.size()); }

// Perimeter (as points) of a rect / rounded rect / ellipse, with a callout tail towards tip.
void Callout(Gdiplus::GraphicsPath& path, const Gdiplus::RectF& r, int base, PointF tip) {
  std::vector<PointF> per;
  float cx = r.X + r.Width / 2, cy = r.Y + r.Height / 2;
  const int N = 160;
  for (int i = 0; i < N; i++) {
    double a = -3.14159265358979 + 2 * 3.14159265358979 * i / N;
    double ex = cos(a), ey = sin(a);
    PointF q;
    if (base == 2) q = PointF((REAL)(cx + ex * r.Width / 2), (REAL)(cy + ey * r.Height / 2));
    else {
      // ray from the centre to the rectangle edge
      double tx = fabs(ex) < 1e-9 ? 1e9 : (r.Width / 2) / fabs(ex), ty = fabs(ey) < 1e-9 ? 1e9 : (r.Height / 2) / fabs(ey);
      double t = std::min(tx, ty);
      q = PointF((REAL)(cx + ex * t), (REAL)(cy + ey * t));
      if (base == 1) {  // round the corners a little
        float rad = std::min(r.Width, r.Height) * 0.16f;
        float dx = std::max(0.0f, fabsf(q.X - cx) - (r.Width / 2 - rad)), dy = std::max(0.0f, fabsf(q.Y - cy) - (r.Height / 2 - rad));
        if (dx > 0 && dy > 0) {
          float ccx = cx + (q.X > cx ? 1 : -1) * (r.Width / 2 - rad), ccy = cy + (q.Y > cy ? 1 : -1) * (r.Height / 2 - rad);
          double aa = atan2(q.Y - ccy, q.X - ccx);
          q = PointF((REAL)(ccx + cos(aa) * rad), (REAL)(ccy + sin(aa) * rad));
        }
      }
    }
    per.push_back(q);
  }
  bool inside = tip.X > r.X && tip.X < r.X + r.Width && tip.Y > r.Y && tip.Y < r.Y + r.Height;
  if (inside) { AbsPoly(path, per); return; }
  double ta = atan2((tip.Y - cy) / std::max(1.0f, r.Height), (tip.X - cx) / std::max(1.0f, r.Width));
  int ti = (int)((ta + 3.14159265358979) / (2 * 3.14159265358979) * N + 0.5) % N;
  int half = N / 22;
  // keep the tip between the two base points
  std::vector<PointF> fixed;
  int start = (ti + half) % N;
  for (int k = 0; k < N; k++) {
    int i = (start + k) % N;
    int d = abs(i - ti);
    d = std::min(d, N - d);
    if (d < half) continue;
    fixed.push_back(per[i]);
  }
  fixed.push_back(tip);
  AbsPoly(path, fixed);
}

void BuildPath(const Shape& sh, const Gdiplus::RectF& r, Gdiplus::GraphicsPath& path) {
  float w = r.Width, h = r.Height, ss = std::min(w, h);
  float X = r.X, Y = r.Y;
  auto P = [&](float x, float y) { return PointF(X + x, Y + y); };
  switch (sh.kind) {
    case Kind::Ellipse: path.AddEllipse(r); break;
    case Kind::RoundRect: {
      float rad = ss * Adj(sh, 0, 16667) / 100000.0f * 2;
      if (rad > 0) {
        path.AddArc(X, Y, rad, rad, 180, 90);
        path.AddArc(X + w - rad, Y, rad, rad, 270, 90);
        path.AddArc(X + w - rad, Y + h - rad, rad, rad, 0, 90);
        path.AddArc(X, Y + h - rad, rad, rad, 90, 90);
        path.CloseFigure();
      } else path.AddRectangle(r);
      break;
    }
    case Kind::Triangle: Poly(path, r, {{Adj(sh, 0, 50000) / 100000.0, 0}, {1, 1}, {0, 1}}); break;
    case Kind::RtTriangle: Poly(path, r, {{0, 0}, {1, 1}, {0, 1}}); break;
    case Kind::Diamond: Poly(path, r, {{0.5, 0}, {1, 0.5}, {0.5, 1}, {0, 0.5}}); break;
    case Kind::Pentagon: Poly(path, r, {{0.5, 0}, {1, 0.382}, {0.809, 1}, {0.191, 1}, {0, 0.382}}); break;
    case Kind::Hexagon: { float a = ss * Adj(sh, 0, 25000) / 100000.0f; AbsPoly(path, {P(a, 0), P(w - a, 0), P(w, h / 2), P(w - a, h), P(a, h), P(0, h / 2)}); break; }
    case Kind::Octagon: { float a = ss * Adj(sh, 0, 29289) / 100000.0f; AbsPoly(path, {P(a, 0), P(w - a, 0), P(w, a), P(w, h - a), P(w - a, h), P(a, h), P(0, h - a), P(0, a)}); break; }
    case Kind::Star5: case Kind::Star4: {
      int n = sh.kind == Kind::Star5 ? 5 : 4;
      double inner = sh.kind == Kind::Star5 ? Adj(sh, 0, 19098) / 50000.0 : Adj(sh, 0, 12500) / 50000.0;
      std::vector<PointF> v;
      for (int i = 0; i < 2 * n; i++) {
        double a = -3.14159265358979 / 2 + i * 3.14159265358979 / n;
        double rr = (i % 2) ? inner : 1.0;
        v.push_back(PointF((REAL)(X + w / 2 + cos(a) * rr * w / 2), (REAL)(Y + h / 2 + sin(a) * rr * h / 2 * (n == 5 ? 1.05 : 1.0))));
      }
      if (n == 5) { float maxy = 0; for (auto& p : v) maxy = std::max(maxy, p.Y); float k = h / std::max(1.0f, maxy - Y); for (auto& p : v) p.Y = Y + (p.Y - Y) * k; }
      AbsPoly(path, v);
      break;
    }
    case Kind::Chevron: { float a = std::min(w, ss * Adj(sh, 0, 50000) / 100000.0f); AbsPoly(path, {P(0, 0), P(w - a, 0), P(w, h / 2), P(w - a, h), P(0, h), P(a, h / 2)}); break; }
    case Kind::HomePlate: { float a = std::min(w, ss * Adj(sh, 0, 50000) / 100000.0f); AbsPoly(path, {P(0, 0), P(w - a, 0), P(w, h / 2), P(w - a, h), P(0, h)}); break; }
    case Kind::Parallelogram: { float a = ss * Adj(sh, 0, 25000) / 100000.0f; AbsPoly(path, {P(a, 0), P(w, 0), P(w - a, h), P(0, h)}); break; }
    case Kind::Trapezoid: { float a = ss * Adj(sh, 0, 25000) / 100000.0f; AbsPoly(path, {P(a, 0), P(w - a, 0), P(w, h), P(0, h)}); break; }
    case Kind::Arrow: case Kind::LeftArrow: case Kind::LeftRightArrow: {
      float sh2 = h * Adj(sh, 0, 50000) / 200000.0f, head = std::min(sh.kind == Kind::LeftRightArrow ? w / 2 : w, ss * Adj(sh, 1, 50000) / 100000.0f);
      float t = h / 2 - sh2, b = h / 2 + sh2;
      if (sh.kind == Kind::Arrow) AbsPoly(path, {P(0, t), P(w - head, t), P(w - head, 0), P(w, h / 2), P(w - head, h), P(w - head, b), P(0, b)});
      else if (sh.kind == Kind::LeftArrow) AbsPoly(path, {P(w, t), P(head, t), P(head, 0), P(0, h / 2), P(head, h), P(head, b), P(w, b)});
      else AbsPoly(path, {P(0, h / 2), P(head, 0), P(head, t), P(w - head, t), P(w - head, 0), P(w, h / 2), P(w - head, h), P(w - head, b), P(head, b), P(head, h)});
      break;
    }
    case Kind::UpArrow: case Kind::DownArrow: {
      float sw = w * Adj(sh, 0, 50000) / 200000.0f, head = std::min(h, ss * Adj(sh, 1, 50000) / 100000.0f);
      float l = w / 2 - sw, rr = w / 2 + sw;
      if (sh.kind == Kind::UpArrow) AbsPoly(path, {P(w / 2, 0), P(w, head), P(rr, head), P(rr, h), P(l, h), P(l, head), P(0, head)});
      else AbsPoly(path, {P(l, 0), P(rr, 0), P(rr, h - head), P(w, h - head), P(w / 2, h), P(0, h - head), P(l, h - head)});
      break;
    }
    case Kind::Plus: { float a = ss * Adj(sh, 0, 25000) / 100000.0f; AbsPoly(path, {P(a, 0), P(w - a, 0), P(w - a, a), P(w, a), P(w, h - a), P(w - a, h - a), P(w - a, h), P(a, h), P(a, h - a), P(0, h - a), P(0, a), P(a, a)}); break; }
    case Kind::Heart: {
      auto Q = [&](double x, double y) { return PointF((REAL)(X + x * w), (REAL)(Y + y * h)); };
      path.StartFigure();
      path.AddBezier(Q(0.5, 0.3), Q(0.5, 0.15), Q(0.35, 0), Q(0.2, 0));
      path.AddBezier(Q(0.2, 0), Q(0.05, 0), Q(0, 0.15), Q(0, 0.3));
      path.AddBezier(Q(0, 0.3), Q(0, 0.55), Q(0.25, 0.75), Q(0.5, 1));
      path.AddBezier(Q(0.5, 1), Q(0.75, 0.75), Q(1, 0.55), Q(1, 0.3));
      path.AddBezier(Q(1, 0.3), Q(1, 0.15), Q(0.95, 0), Q(0.8, 0));
      path.AddBezier(Q(0.8, 0), Q(0.65, 0), Q(0.5, 0.15), Q(0.5, 0.3));
      path.CloseFigure();
      break;
    }
    case Kind::WedgeRect: case Kind::WedgeRoundRect: case Kind::WedgeEllipse: {
      PointF tip((REAL)(X + w / 2 + w * Adj(sh, 0, -20833) / 100000.0), (REAL)(Y + h / 2 + h * Adj(sh, 1, 62500) / 100000.0));
      Callout(path, r, sh.kind == Kind::WedgeRect ? 0 : sh.kind == Kind::WedgeRoundRect ? 1 : 2, tip);
      break;
    }
    case Kind::Cloud: {
      std::vector<PointF> v;
      const int N = 240;
      for (int i = 0; i < N; i++) {
        double a = 2 * 3.14159265358979 * i / N;
        double rr = 0.9 + 0.1 * fabs(sin(a * 5.5));
        v.push_back(PointF((REAL)(X + w / 2 + cos(a) * rr * w / 2), (REAL)(Y + h / 2 + sin(a) * rr * h / 2)));
      }
      AbsPoly(path, v);
      break;
    }
    default: path.AddRectangle(r); break;
  }
}

Gdiplus::Color Col(int c, BYTE a = 255) { return Gdiplus::Color(a, GetRValue(c), GetGValue(c), GetBValue(c)); }

std::unique_ptr<Gdiplus::Brush> MakeFill(int c1, int c2, int ang, const Gdiplus::RectF& r) {
  if (c1 < 0) return nullptr;
  if (c2 < 0 || r.Width < 1 || r.Height < 1) return std::unique_ptr<Gdiplus::Brush>(new Gdiplus::SolidBrush(Col(c1)));
  Gdiplus::RectF rr(r.X - 1, r.Y - 1, r.Width + 2, r.Height + 2);
  auto* b = new Gdiplus::LinearGradientBrush(rr, Col(c1), Col(c2), (REAL)(ang / 60000.0), TRUE);
  b->SetWrapMode(Gdiplus::WrapModeTileFlipXY);
  return std::unique_ptr<Gdiplus::Brush>(b);
}

// GDI gradient for printers (horizontal / vertical, nearest to the angle) inside the current clip.
void GdiGradient(HDC dc, const RECT& r, int c1, int c2, int ang) {
  double deg = fmod(ang / 60000.0 + 360.0, 360.0);
  bool vert = (deg > 45 && deg < 135) || (deg > 225 && deg < 315);
  bool rev = (deg >= 135 && deg <= 225) || (deg >= 225 && deg < 315);
  int a = rev ? c2 : c1, b = rev ? c1 : c2;
  TRIVERTEX v[2] = {{r.left, r.top, (COLOR16)(GetRValue(a) << 8), (COLOR16)(GetGValue(a) << 8), (COLOR16)(GetBValue(a) << 8), 0},
                    {r.right, r.bottom, (COLOR16)(GetRValue(b) << 8), (COLOR16)(GetGValue(b) << 8), (COLOR16)(GetBValue(b) << 8), 0}};
  GRADIENT_RECT g = {0, 1};
  GradientFill(dc, v, 2, &g, 1, vert ? GRADIENT_FILL_RECT_V : GRADIENT_FILL_RECT_H);
}

void DrawPictureGdip(Gdiplus::Graphics& g, const Shape& sh, const Gdiplus::RectF& r) {
  Gdiplus::Bitmap* b = CachedImage(sh.image);
  if (!b) return;
  double l = sh.crop[0] / 100000.0, t = sh.crop[1] / 100000.0, rr = sh.crop[2] / 100000.0, bb = sh.crop[3] / 100000.0;
  double fw = r.Width / std::max(0.01, 1 - l - rr), fh = r.Height / std::max(0.01, 1 - t - bb);
  Gdiplus::RectF full((REAL)(r.X - l * fw), (REAL)(r.Y - t * fh), (REAL)fw, (REAL)fh);
  Gdiplus::GraphicsState st = g.Save();
  g.SetClip(r);
  if (sh.flipH || sh.flipV) {
    float cx = r.X + r.Width / 2, cy = r.Y + r.Height / 2;
    g.TranslateTransform(cx, cy);
    g.ScaleTransform(sh.flipH ? -1.0f : 1.0f, sh.flipV ? -1.0f : 1.0f);
    g.TranslateTransform(-cx, -cy);
  }
  Gdiplus::ImageAttributes ia;
  ia.SetWrapMode(Gdiplus::WrapModeTileFlipXY);
  g.DrawImage(b, full, 0, 0, (REAL)b->GetWidth(), (REAL)b->GetHeight(), Gdiplus::UnitPixel, &ia);
  g.Restore(st);
}

void DrawPictureGdi(HDC dc, const Shape& sh, const RECT& box) {
  Gdiplus::Bitmap* bm = CachedImage(sh.image);
  if (!bm) return;
  UINT w = bm->GetWidth(), h = bm->GetHeight();
  Gdiplus::BitmapData bd;
  Gdiplus::Rect lr(0, 0, w, h);
  Gdiplus::Bitmap flat(w, h, PixelFormat32bppRGB);
  { Gdiplus::Graphics fg(&flat); fg.Clear(Gdiplus::Color(255, 255, 255, 255)); fg.DrawImage(bm, 0, 0, w, h); }
  if (flat.LockBits(&lr, Gdiplus::ImageLockModeRead, PixelFormat32bppRGB, &bd) != Gdiplus::Ok) return;
  BITMAPINFO bi = {};
  bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
  bi.bmiHeader.biWidth = (LONG)w;
  bi.bmiHeader.biHeight = -(LONG)h;
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  SetStretchBltMode(dc, HALFTONE);
  // source rectangle from the crop (clamped; negative crops shrink the destination)
  double cl = sh.crop[0] / 100000.0, ct = sh.crop[1] / 100000.0, cr = sh.crop[2] / 100000.0, cb = sh.crop[3] / 100000.0;
  double bw = box.right - box.left, bh = box.bottom - box.top;
  double fw = bw / std::max(0.01, 1 - cl - cr), fh = bh / std::max(0.01, 1 - ct - cb);
  double fx = box.left - cl * fw, fy = box.top - ct * fh;
  double sx0 = std::max(0.0, cl), sy0 = std::max(0.0, ct), sx1 = std::min(1.0, 1 - cr), sy1 = std::min(1.0, 1 - cb);
  int dl = (int)(fx + sx0 * fw), dt = (int)(fy + sy0 * fh), dr = (int)(fx + sx1 * fw), db = (int)(fy + sy1 * fh);
  int sx = (int)(sx0 * w), sy = (int)(sy0 * h), sw = std::max(1, (int)((sx1 - sx0) * w)), shh = std::max(1, (int)((sy1 - sy0) * h));
  if (sh.flipH) std::swap(dl, dr);
  if (sh.flipV) std::swap(dt, db);
  StretchDIBits(dc, dl, dt, dr - dl, db - dt, sx, (int)h - sy - shh, sw, shh, bd.Scan0, &bi, DIB_RGB_COLORS, SRCCOPY);
  flat.UnlockBits(&bd);
}

void DrawShape(HDC dc, const Deck& d, const Shape& sh, const RECT& rc, double sc, bool hints);

void DrawTable(HDC dc, const Deck& d, const Shape& sh, const RECT& box, double sc, bool printer) {
  const Table& t = sh.table;
  if (t.Rows() == 0 || t.Cols() == 0) return;
  for (int pass = 0; pass < 2; pass++)
    for (int r = 0; r < t.Rows(); r++)
      for (int c = 0; c < t.Cols() && c < (int)t.cells[r].size(); c++) {
        const TableCell& cell = t.cells[r][c];
        if (cell.hMerge || cell.vMerge) continue;
        RECT ce = CellRectEmu(sh, r, c);
        RECT cr = {box.left + (LONG)(ce.left * sc), box.top + (LONG)(ce.top * sc), box.left + (LONG)(ce.right * sc), box.top + (LONG)(ce.bottom * sc)};
        CellLook lk = TableCellLook(d, t, r, c);
        if (pass == 0) {
          if (lk.fill >= 0) { HBRUSH b = CreateSolidBrush((COLORREF)lk.fill); FillRect(dc, &cr, b); DeleteObject(b); }
          Shape tx;
          tx.kind = Kind::Text;
          tx.paras = cell.paras;
          tx.defColor = lk.text;
          tx.defSize = 1800;
          tx.anchor = cell.anchor;
          if (lk.bold) for (auto& p : tx.paras) for (auto& rn : p.runs) rn.b = true;
          DrawText(dc, d, tx, cr, sc, false);
        } else {
          int pw = std::max(1, (int)(12700 * sc + 0.5));
          POINT seg[4][2] = {{{cr.left, cr.top}, {cr.left, cr.bottom}}, {{cr.left, cr.top}, {cr.right, cr.top}}, {{cr.right, cr.top}, {cr.right, cr.bottom}}, {{cr.left, cr.bottom}, {cr.right, cr.bottom}}};
          for (int k = 0; k < 4; k++) {
            if (lk.border[k] < 0) continue;
            HPEN p = CreatePen(PS_SOLID, pw, (COLORREF)lk.border[k]);
            HGDIOBJ o = SelectObject(dc, p);
            MoveToEx(dc, seg[k][0].x, seg[k][0].y, nullptr);
            LineTo(dc, seg[k][1].x + (k % 2 ? 1 : 0), seg[k][1].y + (k % 2 ? 0 : 1));
            SelectObject(dc, o);
            DeleteObject(p);
          }
        }
      }
  (void)printer;
}

void DrawShape(HDC dc, const Deck& d, const Shape& sh, const RECT& rc, double sc, bool hints) {
  if (sh.kind == Kind::Group) {
    for (auto& k : sh.kids) DrawShape(dc, d, k, rc, sc, hints);
    return;
  }
  RECT box = {rc.left + (LONG)floor(sh.x * sc + 0.5), rc.top + (LONG)floor(sh.y * sc + 0.5), rc.left + (LONG)floor((sh.x + sh.cx) * sc + 0.5), rc.top + (LONG)floor((sh.y + sh.cy) * sc + 0.5)};
  float cxp = (box.left + box.right) / 2.0f, cyp = (box.top + box.bottom) / 2.0f;
  double ang = sh.rot / 60000.0;
  XFORM baseXf;
  GetWorldTransform(dc, &baseXf);
  if (ang != 0) {
    XFORM xf;
    double a = ang * 3.14159265358979 / 180.0;
    xf.eM11 = (FLOAT)cos(a); xf.eM12 = (FLOAT)sin(a); xf.eM21 = (FLOAT)-sin(a); xf.eM22 = (FLOAT)cos(a);
    xf.eDx = (FLOAT)(cxp - cxp * cos(a) + cyp * sin(a));
    xf.eDy = (FLOAT)(cyp - cxp * sin(a) - cyp * cos(a));
    ModifyWorldTransform(dc, &xf, MWT_LEFTMULTIPLY);
  }
  bool printer = GetDeviceCaps(dc, TECHNOLOGY) == DT_RASPRINTER;
  if (sh.kind == Kind::Table) {
    DrawTable(dc, d, sh, box, sc, printer);
    SetWorldTransform(dc, &baseXf);
    return;
  }
  Gdiplus::RectF r((REAL)box.left, (REAL)box.top, (REAL)(box.right - box.left), (REAL)(box.bottom - box.top));
  if (printer) {
    // GDI+ output is dropped by some print drivers (e.g. Microsoft Print to PDF): use plain GDI.
    int l = box.left, t = box.top, rr = box.right, b = box.bottom;
    if (sh.kind == Kind::Picture) DrawPictureGdi(dc, sh, box);
    else if (sh.kind == Kind::Line) {
      HPEN pn = CreatePen(PS_SOLID, std::max(1, (int)(sh.lineW * sc)), (COLORREF)(sh.line >= 0 ? sh.line : 0));
      HGDIOBJ op = SelectObject(dc, pn);
      MoveToEx(dc, sh.flipH ? rr : l, sh.flipV ? b : t, nullptr);
      LineTo(dc, sh.flipH ? l : rr, sh.flipV ? t : b);
      SelectObject(dc, op);
      DeleteObject(pn);
    } else if (sh.kind != Kind::Text || sh.fill >= 0 || sh.line >= 0) {
      Gdiplus::GraphicsPath path;
      Shape tmp = sh;
      if (tmp.kind == Kind::Text) tmp.kind = Kind::Rect;
      BuildPath(tmp, r, path);
      if (sh.flipH || sh.flipV) {
        Gdiplus::Matrix m;
        m.Translate(cxp, cyp);
        m.Scale(sh.flipH ? -1.0f : 1.0f, sh.flipV ? -1.0f : 1.0f);
        m.Translate(-cxp, -cyp);
        path.Transform(&m);
      }
      path.Flatten(nullptr, 0.25f);
      int n = path.GetPointCount();
      std::vector<PointF> pf(n);
      std::vector<BYTE> ty(n);
      path.GetPathPoints(pf.data(), n);
      path.GetPathTypes(ty.data(), n);
      // split into figures
      std::vector<POINT> pts;
      std::vector<INT> counts;
      for (int i = 0; i < n; i++) {
        if ((ty[i] & Gdiplus::PathPointTypePathTypeMask) == Gdiplus::PathPointTypeStart) counts.push_back(0);
        if (counts.empty()) counts.push_back(0);
        pts.push_back({(LONG)pf[i].X, (LONG)pf[i].Y});
        counts.back()++;
      }
      if (sh.fill >= 0 && sh.fill2 >= 0 && !pts.empty()) {
        SaveDC(dc);
        BeginPath(dc);
        PolyPolygon(dc, pts.data(), counts.data(), (int)counts.size());
        EndPath(dc);
        SelectClipPath(dc, RGN_AND);
        GdiGradient(dc, box, sh.fill, sh.fill2, sh.gradAng);
        RestoreDC(dc, -1);
      }
      HBRUSH br = sh.fill >= 0 && sh.fill2 < 0 ? CreateSolidBrush((COLORREF)sh.fill) : nullptr;
      HPEN pn = sh.line >= 0 ? CreatePen(PS_SOLID, std::max(1, (int)(sh.lineW * sc)), (COLORREF)sh.line) : nullptr;
      HGDIOBJ ob = SelectObject(dc, br ? (HGDIOBJ)br : GetStockObject(NULL_BRUSH));
      HGDIOBJ op = SelectObject(dc, pn ? (HGDIOBJ)pn : GetStockObject(NULL_PEN));
      if (!pts.empty() && (br || pn)) PolyPolygon(dc, pts.data(), counts.data(), (int)counts.size());
      SelectObject(dc, ob);
      SelectObject(dc, op);
      if (br) DeleteObject(br);
      if (pn) DeleteObject(pn);
    }
  } else {
    // GDI+ does not follow the GDI world transform: rotate explicitly.
    XFORM cur;
    GetWorldTransform(dc, &cur);
    XFORM id = {1, 0, 0, 1, 0, 0};
    SetWorldTransform(dc, &id);
    {
      Gdiplus::Graphics g(dc);
      g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
      g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
      g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
      Gdiplus::Matrix wm(cur.eM11, cur.eM12, cur.eM21, cur.eM22, cur.eDx, cur.eDy);
      g.SetTransform(&wm);
      bool closed = sh.kind != Kind::Picture && sh.kind != Kind::Line;
      Gdiplus::GraphicsPath path;
      if (closed) {
        Shape tmp = sh;
        if (tmp.kind == Kind::Text) tmp.kind = Kind::Rect;
        BuildPath(tmp, r, path);
        if (sh.flipH || sh.flipV) {
          Gdiplus::Matrix m;
          m.Translate(cxp, cyp);
          m.Scale(sh.flipH ? -1.0f : 1.0f, sh.flipV ? -1.0f : 1.0f);
          m.Translate(-cxp, -cyp);
          path.Transform(&m);
        }
      }
      // shadow: offset, softened by a few translucent passes
      if (sh.shadow && (sh.kind == Kind::Picture || (closed && (sh.fill >= 0 || sh.line >= 0)))) {
        float off = (float)std::max(1.0, 38100 * sc);
        for (int k = 3; k >= 0; k--) {
          float grow = (float)(k * std::max(0.5, 12700 * sc));
          Gdiplus::SolidBrush sb(Gdiplus::Color((BYTE)(k == 0 ? 60 : 22), 0, 0, 0));
          Gdiplus::GraphicsPath sp;
          if (closed) { sp.AddPath(&path, FALSE); }
          else sp.AddRectangle(r);
          Gdiplus::Matrix m;
          m.Translate(off, off);
          sp.Transform(&m);
          if (grow > 0) { Gdiplus::Pen gp(Gdiplus::Color((BYTE)22, 0, 0, 0), grow * 2); gp.SetLineJoin(Gdiplus::LineJoinRound); g.DrawPath(&gp, &sp); }
          g.FillPath(&sb, &sp);
        }
      }
      if (sh.kind == Kind::Picture) {
        DrawPictureGdip(g, sh, r);
        if (sh.line >= 0) { Gdiplus::Pen p(Col(sh.line), (REAL)std::max(1.0, sh.lineW * sc)); g.DrawRectangle(&p, r); }
      } else if (sh.kind == Kind::Line) {
        float x1 = sh.flipH ? r.X + r.Width : r.X, x2 = sh.flipH ? r.X : r.X + r.Width;
        float y1 = sh.flipV ? r.Y + r.Height : r.Y, y2 = sh.flipV ? r.Y : r.Y + r.Height;
        Gdiplus::Pen p(Col(sh.line >= 0 ? sh.line : 0), (REAL)std::max(1.0, sh.lineW * sc));
        g.DrawLine(&p, x1, y1, x2, y2);
      } else {
        auto brush = MakeFill(sh.fill, sh.fill2, sh.gradAng, r);
        if (brush) g.FillPath(brush.get(), &path);
        if (sh.line >= 0) { Gdiplus::Pen p(Col(sh.line), (REAL)std::max(1.0, sh.lineW * sc)); g.DrawPath(&p, &path); }
      }
    }
    SetWorldTransform(dc, &cur);
  }
  if (sh.kind != Kind::Picture && sh.kind != Kind::Line) DrawText(dc, d, sh, box, sc, hints);
  SetWorldTransform(dc, &baseXf);
}

void DrawBackground(HDC dc, const Slide& s, const Slide* base, const RECT& rc) {
  const Slide* src = &s;
  if (s.bg < 0 && s.bgImage.empty() && base) src = base;
  if (!src->bgImage.empty()) {
    if (Gdiplus::Bitmap* b = CachedImage(src->bgImage)) {
      bool printer = GetDeviceCaps(dc, TECHNOLOGY) == DT_RASPRINTER;
      if (printer) {
        Shape p;
        p.kind = Kind::Picture;
        p.image = src->bgImage;
        DrawPictureGdi(dc, p, rc);
      } else {
        Gdiplus::Graphics g(dc);
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        g.DrawImage(b, Gdiplus::Rect(rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top));
      }
      return;
    }
  }
  int c = src->bg >= 0 ? src->bg : RGB(255, 255, 255);
  if (src->bg >= 0 && src->bg2 >= 0) {
    if (GetDeviceCaps(dc, TECHNOLOGY) == DT_RASPRINTER) { GdiGradient(dc, rc, src->bg, src->bg2, src->bgAng); return; }
    Gdiplus::Graphics g(dc);
    Gdiplus::RectF r((REAL)rc.left, (REAL)rc.top, (REAL)(rc.right - rc.left), (REAL)(rc.bottom - rc.top));
    auto b = MakeFill(src->bg, src->bg2, src->bgAng, r);
    g.FillRectangle(b.get(), r);
    return;
  }
  HBRUSH bg = CreateSolidBrush((COLORREF)c);
  FillRect(dc, &rc, bg);
  DeleteObject(bg);
}

HDC MeasureDC() {
  static HDC dc = nullptr;
  if (!dc) { HDC s = GetDC(nullptr); dc = CreateCompatibleDC(s); ReleaseDC(nullptr, s); }
  return dc;
}

}  // namespace

void RenderSlideEx(HDC dc, const Deck& d, const Slide& s, const RECT& rc, const RenderOpts& o) {
  GdiplusStartupOnce();
  double sc = (rc.right - rc.left) / (double)d.cx;
  const Slide* base = (s.layout >= 0 && s.layout < (int)d.layouts.size()) ? &d.layouts[s.layout].base : nullptr;
  SaveDC(dc);
  IntersectClipRect(dc, rc.left, rc.top, rc.right, rc.bottom);
  SetGraphicsMode(dc, GM_ADVANCED);
  if (o.only < 0) {
    DrawBackground(dc, s, base, rc);
    if (base && !s.hideMaster)
      for (auto& sh : base->shapes) DrawShape(dc, d, sh, rc, sc, false);
  }
  for (size_t i = 0; i < s.shapes.size(); i++) {
    if (o.only >= 0 && (int)i != o.only) continue;
    if (o.visible && i < o.visible->size() && !(*o.visible)[i]) continue;
    DrawShape(dc, d, s.shapes[i], rc, sc, o.hints);
  }
  RestoreDC(dc, -1);
}

void RenderSlide(HDC dc, const Deck& d, const Slide& s, const RECT& rc, bool hints) {
  RenderOpts o;
  o.hints = hints;
  RenderSlideEx(dc, d, s, rc, o);
}

long long MeasureTextEmu(const Deck& d, const Shape& sh, double scale) {
  const double sc = 96.0 / 914400.0 * 2;  // 192 dpi
  Shape t = sh;
  t.fontScale = scale;
  RECT box = {0, 0, (LONG)(sh.cx * sc), 100000};
  HDC dc = MeasureDC();
  int px = DrawText(dc, d, t, box, sc, false, false);
  return (long long)(px / sc);
}

RECT CellRectEmu(const Shape& sh, int r, int c) {
  const Table& t = sh.table;
  long long x = 0, y = 0;
  for (int i = 0; i < c && i < t.Cols(); i++) x += t.cols[i];
  for (int i = 0; i < r && i < t.Rows(); i++) y += t.rows[i];
  long long w = 0, h = 0;
  const TableCell* cell = (r < t.Rows() && c < (int)t.cells[r].size()) ? &t.cells[r][c] : nullptr;
  int gs = cell ? std::max(1, cell->gridSpan) : 1, rs = cell ? std::max(1, cell->rowSpan) : 1;
  for (int i = c; i < c + gs && i < t.Cols(); i++) w += t.cols[i];
  for (int i = r; i < r + rs && i < t.Rows(); i++) h += t.rows[i];
  return {(LONG)x, (LONG)y, (LONG)(x + w), (LONG)(y + h)};
}

void AutoFit(const Deck& d, Shape& sh) {
  if (sh.kind == Kind::Group) { for (auto& k : sh.kids) AutoFit(d, k); return; }
  if (sh.kind == Kind::Table) {
    Table& t = sh.table;
    for (int r = 0; r < t.Rows(); r++) {
      long long need = 0;
      for (int c = 0; c < t.Cols() && c < (int)t.cells[r].size(); c++) {
        const TableCell& cell = t.cells[r][c];
        if (cell.hMerge || cell.vMerge || cell.rowSpan > 1) continue;
        Shape tx;
        tx.kind = Kind::Text;
        tx.paras = cell.paras;
        tx.defSize = 1800;
        RECT ce = CellRectEmu(sh, r, c);
        tx.cx = ce.right - ce.left;
        if (TableCellLook(d, t, r, c).bold) for (auto& p : tx.paras) for (auto& rn : p.runs) rn.b = true;
        need = std::max(need, MeasureTextEmu(d, tx, 1.0));
      }
      if (need > t.rows[r]) t.rows[r] = need;
    }
    long long h = 0, w = 0;
    for (auto v : t.rows) h += v;
    for (auto v : t.cols) w += v;
    sh.cy = h;
    sh.cx = w;
    return;
  }
  if (sh.kind == Kind::Picture || sh.kind == Kind::Line || sh.paras.empty()) return;
  if (sh.autofit == 2) {
    long long h = MeasureTextEmu(d, sh, 1.0);
    sh.fontScale = 1.0;
    if (h > 0) sh.cy = h;
  } else if (sh.autofit == 1) {
    long long avail = sh.cy;
    if (MeasureTextEmu(d, sh, 1.0) <= avail) { sh.fontScale = 1.0; return; }
    double lo = 0.25, hi = 1.0;
    for (int i = 0; i < 12; i++) {
      double mid = (lo + hi) / 2;
      if (MeasureTextEmu(d, sh, mid) <= avail) lo = mid; else hi = mid;
    }
    sh.fontScale = std::max(0.25, floor(lo * 40) / 40.0);  // 2.5% steps
  }
}

// ---------------------------------------------------------------- table styles
const std::vector<TableStyleInfo>& TableStyles() {
  static const std::vector<TableStyleInfo> v = {
      {"{5C22544A-7EE6-4342-B048-85BDC9FD1C3A}", L"Medium Style 2 - Accent 1", L"中度样式 2 - 强调 1"},
      {"{21E4AEA4-8DFA-4A89-87EB-49C32662AFE0}", L"Medium Style 2 - Accent 2", L"中度样式 2 - 强调 2"},
      {"{F5AB1C69-6EDB-4FF4-983F-18BD219EF322}", L"Medium Style 2 - Accent 3", L"中度样式 2 - 强调 3"},
      {"{00A15C55-8517-42AA-B614-E9B94910E393}", L"Medium Style 2 - Accent 4", L"中度样式 2 - 强调 4"},
      {"{7DF18680-E054-41AD-8BC1-D1AEF772440D}", L"Medium Style 2 - Accent 5", L"中度样式 2 - 强调 5"},
      {"{93296810-A885-4BE3-A3E7-6D5BEEA58F35}", L"Medium Style 2 - Accent 6", L"中度样式 2 - 强调 6"},
      {"{073A0DAA-6AF3-43AB-8588-CEC1D06C72B9}", L"Medium Style 2", L"中度样式 2"},
      {"{5940675A-B579-460E-94D1-54222C63F5DA}", L"No Style, Table Grid", L"无样式，网格型"},
      {"{2D5ABB26-0587-4C30-8999-92F81FD0307C}", L"No Style, No Grid", L"无样式，无网格"},
      {"{3B4B98B0-60AC-42C2-AFA5-B58CD77FA1E5}", L"Light Style 1 - Accent 1", L"浅色样式 1 - 强调 1"},
      {"{69012ECD-51FC-41F1-AA8D-1B2483CD663E}", L"Light Style 2 - Accent 1", L"浅色样式 2 - 强调 1"},
  };
  return v;
}

namespace {
COLORREF Tint(COLORREF c, double t) {  // t = share of the colour, rest white
  return RGB((int)(GetRValue(c) * t + 255 * (1 - t) + 0.5), (int)(GetGValue(c) * t + 255 * (1 - t) + 0.5), (int)(GetBValue(c) * t + 255 * (1 - t) + 0.5));
}
}  // namespace

CellLook TableCellLook(const Deck& d, const Table& t, int r, int c) {
  CellLook lk;
  lk.fill = -1;
  for (int& b : lk.border) b = -1;
  lk.text = (int)d.scheme.front();
  lk.bold = false;
  int style = -1;
  const auto& st = TableStyles();
  for (size_t i = 0; i < st.size(); i++) if (t.styleId == st[i].id) style = (int)i;
  int nr = t.Rows(), nc = t.Cols();
  bool first = t.firstRow && r == 0, last = t.lastRow && r == nr - 1 && nr > 1;
  bool fcol = t.firstCol && c == 0, lcol = t.lastCol && c == nc - 1 && nc > 1;
  if (style >= 0 && style <= 6) {
    COLORREF acc = style == 6 ? d.scheme[0] : d.scheme[4 + style];
    COLORREF lt1 = d.scheme[1];
    lk.fill = (int)Tint(acc, 0.2);
    int dataRow = r - (t.firstRow ? 1 : 0);
    int dataCol = c - (t.firstCol ? 1 : 0);
    if (t.bandRow && dataRow >= 0 && dataRow % 2 == 0) lk.fill = (int)Tint(acc, 0.4);
    if (t.bandCol && dataCol >= 0 && dataCol % 2 == 0) lk.fill = (int)Tint(acc, 0.4);
    for (int& b : lk.border) b = (int)lt1;
    if (first || last || fcol || lcol) { lk.fill = (int)acc; lk.text = (int)lt1; lk.bold = true; }
  } else if (style == 7) {
    for (int& b : lk.border) b = (int)d.scheme[0];
  } else if (style == 9) {  // Light Style 1: horizontal rules in the accent, banded tint
    COLORREF acc = d.scheme[4];
    int dataRow = r - (t.firstRow ? 1 : 0);
    if (t.bandRow && dataRow >= 0 && dataRow % 2 == 0) lk.fill = (int)Tint(acc, 0.2);
    if (r == 0) lk.border[1] = (int)acc;
    if (r == nr - 1) lk.border[3] = (int)acc;
    if (first) { lk.bold = true; lk.border[3] = (int)acc; }
    if (last || fcol || lcol) lk.bold = true;
  } else if (style == 10) {  // Light Style 2: accent frame and header
    COLORREF acc = d.scheme[4];
    if (r == 0) lk.border[1] = (int)acc;
    if (r == nr - 1) lk.border[3] = (int)acc;
    if (c == 0) lk.border[0] = (int)acc;
    if (c == nc - 1) lk.border[2] = (int)acc;
    if (t.bandRow && r > 0) lk.border[1] = (int)acc;
    if (first) { lk.fill = (int)acc; lk.text = (int)d.scheme[1]; lk.bold = true; }
    if (last || fcol || lcol) lk.bold = true;
  }
  const TableCell& cell = t.cells[r][c];
  if (cell.fill != -2) lk.fill = cell.fill;
  int bs[4] = {cell.bL, cell.bT, cell.bR, cell.bB};
  for (int k = 0; k < 4; k++) if (bs[k] != -2) lk.border[k] = bs[k];
  return lk;
}

// ---------------------------------------------------------------- colour schemes
const std::vector<SchemeInfo>& ColorSchemes() {
  static const std::vector<SchemeInfo> v = {
      {L"Default", L"默认", {RGB(0, 0, 0), RGB(255, 255, 255), RGB(0x44, 0x54, 0x6A), RGB(0xE7, 0xE6, 0xE6), RGB(0x44, 0x72, 0xC4), RGB(0xED, 0x7D, 0x31), RGB(0xA5, 0xA5, 0xA5), RGB(0xFF, 0xC0, 0x00), RGB(0x5B, 0x9B, 0xD5), RGB(0x70, 0xAD, 0x47), RGB(0x05, 0x63, 0xC1), RGB(0x95, 0x4F, 0x72)}},
      {L"Classic", L"经典", {RGB(0, 0, 0), RGB(255, 255, 255), RGB(0x44, 0x54, 0x6A), RGB(0xE7, 0xE6, 0xE6), RGB(0x5B, 0x9B, 0xD5), RGB(0xED, 0x7D, 0x31), RGB(0xA5, 0xA5, 0xA5), RGB(0xFF, 0xC0, 0x00), RGB(0x44, 0x72, 0xC4), RGB(0x70, 0xAD, 0x47), RGB(0x05, 0x63, 0xC1), RGB(0x95, 0x4F, 0x72)}},
      {L"Blue", L"蓝色", {RGB(0, 0, 0), RGB(255, 255, 255), RGB(0x17, 0x40, 0x6D), RGB(0xDB, 0xEF, 0xF9), RGB(0x0F, 0x6F, 0xC6), RGB(0x00, 0x9D, 0xD9), RGB(0x0B, 0xD0, 0xD9), RGB(0x10, 0xCF, 0x9B), RGB(0x7C, 0xCA, 0x62), RGB(0xA5, 0xC2, 0x49), RGB(0xF4, 0x91, 0x00), RGB(0x85, 0xDF, 0xD0)}},
      {L"Green", L"绿色", {RGB(0, 0, 0), RGB(255, 255, 255), RGB(0x45, 0x5F, 0x51), RGB(0xE3, 0xDE, 0xD1), RGB(0x54, 0x9E, 0x39), RGB(0x8A, 0xB8, 0x33), RGB(0xC0, 0xCF, 0x3A), RGB(0x02, 0x96, 0x76), RGB(0x4A, 0xB5, 0xC4), RGB(0x09, 0x89, 0xB1), RGB(0x6B, 0x9F, 0x25), RGB(0xBA, 0x69, 0x06)}},
      {L"Red Orange", L"红橙色", {RGB(0, 0, 0), RGB(255, 255, 255), RGB(0x50, 0x50, 0x46), RGB(0xEE, 0xEC, 0xE1), RGB(0xE8, 0x4C, 0x22), RGB(0xFF, 0xBD, 0x47), RGB(0xB6, 0x48, 0x26), RGB(0xFF, 0x87, 0x37), RGB(0x8D, 0x72, 0x6A), RGB(0xA6, 0x2F, 0x23), RGB(0xCC, 0x99, 0x00), RGB(0x96, 0xA9, 0xA9)}},
      {L"Violet", L"紫罗兰色", {RGB(0, 0, 0), RGB(255, 255, 255), RGB(0x37, 0x37, 0x45), RGB(0xDC, 0xD8, 0xDC), RGB(0xAD, 0x84, 0xC6), RGB(0x87, 0x84, 0xC7), RGB(0x5D, 0x73, 0x9A), RGB(0x69, 0x97, 0xAF), RGB(0x84, 0xAC, 0xB6), RGB(0x6F, 0x81, 0x83), RGB(0x69, 0xA0, 0x20), RGB(0x8C, 0x8C, 0x8C)}},
      {L"Grayscale", L"灰度", {RGB(0, 0, 0), RGB(255, 255, 255), RGB(0, 0, 0), RGB(0xF8, 0xF8, 0xF8), RGB(0xDD, 0xDD, 0xDD), RGB(0xB2, 0xB2, 0xB2), RGB(0x96, 0x96, 0x96), RGB(0x80, 0x80, 0x80), RGB(0x5F, 0x5F, 0x5F), RGB(0x4D, 0x4D, 0x4D), RGB(0x5F, 0x5F, 0x5F), RGB(0x91, 0x91, 0x91)}},
  };
  return v;
}

namespace {
void Remap(int& c, const std::map<COLORREF, COLORREF>& m) {
  if (c < 0) return;
  auto it = m.find((COLORREF)c);
  if (it != m.end()) c = (int)it->second;
}
void RemapShape(Shape& sh, const std::map<COLORREF, COLORREF>& m) {
  Remap(sh.fill, m); Remap(sh.fill2, m); Remap(sh.line, m); Remap(sh.defColor, m);
  for (auto& p : sh.paras) for (auto& r : p.runs) Remap(r.color, m);
  for (auto& k : sh.kids) RemapShape(k, m);
  for (auto& row : sh.table.cells)
    for (auto& c : row) {
      Remap(c.fill, m); Remap(c.bL, m); Remap(c.bR, m); Remap(c.bT, m); Remap(c.bB, m);
      for (auto& p : c.paras) for (auto& r : p.runs) Remap(r.color, m);
    }
}
void RemapSlide(Slide& s, const std::map<COLORREF, COLORREF>& m) {
  Remap(s.bg, m); Remap(s.bg2, m);
  for (auto& sh : s.shapes) RemapShape(sh, m);
}
// lighter / darker variants used by the colour pickers and theme styles
COLORREF Mix(COLORREF c, COLORREF o, double t) { return RGB((int)(GetRValue(c) * (1 - t) + GetRValue(o) * t), (int)(GetGValue(c) * (1 - t) + GetGValue(o) * t), (int)(GetBValue(c) * (1 - t) + GetBValue(o) * t)); }
}  // namespace

void ApplyColorScheme(Deck& d, const std::vector<COLORREF>& scheme, const std::wstring& name) {
  std::map<COLORREF, COLORREF> m;
  // map the accent / dark2 colours and their usual tints and shades; black and white stay
  for (int i = 2; i < 12 && i < (int)scheme.size() && i < (int)d.scheme.size(); i++) {
    if (d.scheme[i] == scheme[i]) continue;
    if (!m.count(d.scheme[i])) m[d.scheme[i]] = scheme[i];
    static const double t[] = {0.2, 0.4, 0.6, 0.8};
    for (double k : t) {
      COLORREF a = Mix(d.scheme[i], RGB(255, 255, 255), k), b = Mix(scheme[i], RGB(255, 255, 255), k);
      if (!m.count(a)) m[a] = b;
      a = Mix(d.scheme[i], RGB(0, 0, 0), k / 2); b = Mix(scheme[i], RGB(0, 0, 0), k / 2);
      if (!m.count(a)) m[a] = b;
    }
  }
  for (auto& s : d.slides) RemapSlide(s, m);
  for (auto& l : d.layouts) { RemapSlide(l.base, m); for (auto& p : l.ph) RemapShape(p, m); }
  d.scheme = scheme;
  d.schemeName = name;
}

}  // namespace sl
}  // namespace qcsd
