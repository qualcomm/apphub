// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// PDF annotations with appearance streams and AcroForm filling (see pdfannot.h).
#include "pdfannot.h"
#include "pdftext.h"
#include <algorithm>
#include <cmath>
#include <ctime>
#include <functional>

namespace qcsd {

using namespace Gdiplus;
using pdf::Num;
using pdf::P;
using pdf::T;

namespace {

// display <-> user transform of a page
struct Xf {
  double a = 1, b = 0, c = 0, d = -1, e = 0, f = 792;  // display -> user
  void U(double x, double y, double& X, double& Y) const { X = a * x + c * y + e; Y = b * x + d * y + f; }
  void D(double X, double Y, double& x, double& y) const {
    double det = a * d - b * c;
    if (std::fabs(det) < 1e-12) det = 1;
    double px = X - e, py = Y - f;
    x = (px * d - py * c) / det;
    y = (-px * b + py * a) / det;
  }
  std::string Matrix() const { return Num(a) + " " + Num(b) + " " + Num(c) + " " + Num(d) + " " + Num(e) + " " + Num(f); }
  P MatrixArr() const { return pdf::MakeArr({pdf::MakeReal(a), pdf::MakeReal(b), pdf::MakeReal(c), pdf::MakeReal(d), pdf::MakeReal(e), pdf::MakeReal(f)}); }
};

Xf GetXf(pdf::Document& doc, const pdf::Page& pg) {
  Xf x;
  sscanf(doc.DisplayMatrix(pg).c_str(), "%lf %lf %lf %lf %lf %lf", &x.a, &x.b, &x.c, &x.d, &x.e, &x.f);
  return x;
}

std::vector<double> Nums(pdf::Document& doc, const P& o) {
  std::vector<double> v;
  P a = doc.Resolve(o);
  if (a && a->t == T::Array) for (auto& x : a->a) { P n = doc.Resolve(x); v.push_back(n && n->t == T::Num ? n->n : 0); }
  return v;
}

P NumArr(const std::vector<double>& v) {
  std::vector<P> items;
  for (double x : v) items.push_back(pdf::MakeReal(std::round(x * 1000) / 1000));
  return pdf::MakeArr(items);
}

RectF DispRect(const Xf& x, const std::vector<double>& r) {
  if (r.size() < 4) return RectF();
  double x0, y0, x1, y1;
  x.D(r[0], r[1], x0, y0);
  x.D(r[2], r[3], x1, y1);
  return RectF((float)std::min(x0, x1), (float)std::min(y0, y1), (float)std::fabs(x1 - x0), (float)std::fabs(y1 - y0));
}

std::vector<double> UserRect(const Xf& x, const RectF& r) {
  double x0, y0, x1, y1;
  x.U(r.X, r.Y, x0, y0);
  x.U(r.X + r.Width, r.Y + r.Height, x1, y1);
  return {std::min(x0, x1), std::min(y0, y1), std::max(x0, x1), std::max(y0, y1)};
}

COLORREF ColorOf(pdf::Document& doc, const P& o, bool* has = nullptr) {
  std::vector<double> c = Nums(doc, o);
  auto b = [](double v) { return (BYTE)std::lround(std::clamp(v, 0.0, 1.0) * 255); };
  if (has) *has = !c.empty();
  if (c.size() == 1) return RGB(b(c[0]), b(c[0]), b(c[0]));
  if (c.size() == 3) return RGB(b(c[0]), b(c[1]), b(c[2]));
  if (c.size() == 4) return RGB(b((1 - c[0]) * (1 - c[3])), b((1 - c[1]) * (1 - c[3])), b((1 - c[2]) * (1 - c[3])));
  if (has) *has = false;
  return RGB(0, 0, 0);
}

P ColorArr(COLORREF c) { return pdf::MakeArr({pdf::MakeReal(GetRValue(c) / 255.0), pdf::MakeReal(GetGValue(c) / 255.0), pdf::MakeReal(GetBValue(c) / 255.0)}); }
std::string Rg(COLORREF c, bool stroke) {
  return Num(GetRValue(c) / 255.0) + " " + Num(GetGValue(c) / 255.0) + " " + Num(GetBValue(c) / 255.0) + (stroke ? " RG\n" : " rg\n");
}
std::string Pt(double x, double y) { return Num(x, 2) + " " + Num(y, 2); }

std::wstring Str(pdf::Document& doc, const P& o) {
  P s = doc.Resolve(o);
  return s && s->t == T::Str ? pdf::DecodeTextString(s->s) : std::wstring();
}
std::string NameOf(pdf::Document& doc, const P& o) {
  P s = doc.Resolve(o);
  return s && s->t == T::Name ? s->s : std::string();
}

AnnotKind KindOf(const std::string& st) {
  if (st == "Highlight") return AnnotKind::Highlight;
  if (st == "Underline") return AnnotKind::Underline;
  if (st == "StrikeOut") return AnnotKind::StrikeOut;
  if (st == "Squiggly") return AnnotKind::Squiggly;
  if (st == "Text") return AnnotKind::Note;
  if (st == "Ink") return AnnotKind::Ink;
  if (st == "Square") return AnnotKind::Square;
  if (st == "Circle") return AnnotKind::Circle;
  if (st == "FreeText") return AnnotKind::FreeText;
  return AnnotKind::Other;
}

float BorderWidth(pdf::Document& doc, const P& a, float def) {
  P bs = doc.Resolve(a->Get("BS"));
  if (bs && bs->IsDict()) { P w = doc.Resolve(bs->Get("W")); if (w && w->t == T::Num) return (float)w->n; }
  std::vector<double> b = Nums(doc, a->Get("Border"));
  if (b.size() >= 3) return (float)b[2];
  return def;
}

// Parses a /DS default style ("font: bold 12pt 'Microsoft YaHei'; color:#FF0000") and /DA.
void ParseStyle(pdf::Document& doc, const P& a, std::wstring& font, float& size, COLORREF& color) {
  std::wstring ds = Str(doc, a->Get("DS"));
  std::wstring low = ds;
  for (auto& ch : low) ch = (wchar_t)towlower(ch);
  size_t f = low.find(L"font:");
  if (f != std::wstring::npos) {
    size_t e = ds.find(L';', f);
    std::wstring spec = ds.substr(f + 5, e == std::wstring::npos ? std::wstring::npos : e - f - 5);
    size_t pt = spec.find(L"pt");
    if (pt != std::wstring::npos) {
      size_t s = pt;
      while (s > 0 && (iswdigit(spec[s - 1]) || spec[s - 1] == L'.')) s--;
      float v = (float)_wtof(spec.substr(s, pt - s).c_str());
      if (v > 1 && v < 500) size = v;
      std::wstring fam = Trim(spec.substr(pt + 2));
      size_t comma = fam.find(L',');
      if (comma != std::wstring::npos) fam = fam.substr(0, comma);
      fam.erase(std::remove(fam.begin(), fam.end(), L'\''), fam.end());
      fam.erase(std::remove(fam.begin(), fam.end(), L'"'), fam.end());
      fam = Trim(fam);
      if (!fam.empty() && fam != L"Helvetica" && fam != L"sans-serif") font = fam;
    }
  }
  size_t c = low.find(L"color:");
  if (c != std::wstring::npos) {
    size_t h = ds.find(L'#', c);
    if (h != std::wstring::npos && h + 7 <= ds.size()) { COLORREF v; if (ParseHex(U8(ds.substr(h + 1, 6)), v)) color = v; }
  } else {
    // /DA "... r g b rg" / "g g" / "Tf"
    P da = doc.Resolve(a->Get("DA"));
    if (da && da->t == T::Str) {
      std::vector<double> nums;
      pdf::ParseContent(da->s, [&](const std::string& op, std::vector<P>& args) {
        std::vector<double> v;
        for (auto& x : args) if (x->t == T::Num) v.push_back(x->n);
        auto b = [](double x) { return (BYTE)std::lround(std::clamp(x, 0.0, 1.0) * 255); };
        if (op == "rg" && v.size() >= 3) color = RGB(b(v[0]), b(v[1]), b(v[2]));
        else if (op == "g" && v.size() >= 1) color = RGB(b(v[0]), b(v[0]), b(v[0]));
        else if (op == "Tf" && v.size() >= 1 && v[0] > 1) size = (float)v[0];
      });
    }
  }
}

P FormStream(pdf::Document& doc, const std::string& content, const std::vector<double>& bbox, const P& matrix, const P& res) {
  P s = pdf::MakeFlateStream(content);
  s->Set("Type", pdf::MakeName("XObject"));
  s->Set("Subtype", pdf::MakeName("Form"));
  s->Set("BBox", NumArr(bbox));
  if (matrix) s->Set("Matrix", matrix);
  s->Set("Resources", res ? res : pdf::MakeDict());
  return doc.Ref(s);
}

// Regenerates /AP /N of a QCOM-SmartDesk-supported annotation (a is modified; it must be a private copy).
bool BuildAP(pdf::Document& doc, const Xf& xf, const P& a) {
  std::string st = NameOf(doc, a->Get("Subtype"));
  AnnotKind k = KindOf(st);
  if (k == AnnotKind::Other) return false;
  std::vector<double> r = Nums(doc, a->Get("Rect"));
  if (r.size() < 4) return false;
  RectF dr = DispRect(xf, r);
  std::vector<double> bbox = {dr.X, dr.Y, dr.X + dr.Width, dr.Y + dr.Height};
  bool hasC;
  COLORREF col = ColorOf(doc, a->Get("C"), &hasC);
  std::string c;
  P res = pdf::MakeDict();
  switch (k) {
    case AnnotKind::Highlight: case AnnotKind::Underline: case AnnotKind::StrikeOut: case AnnotKind::Squiggly: {
      if (!hasC) col = k == AnnotKind::Highlight ? RGB(255, 225, 0) : RGB(220, 0, 0);
      std::vector<double> q = Nums(doc, a->Get("QuadPoints"));
      if (k == AnnotKind::Highlight) {
        P gs = pdf::MakeDict();
        gs->Set("Type", pdf::MakeName("ExtGState"));
        gs->Set("BM", pdf::MakeName("Multiply"));
        P eg = pdf::MakeDict();
        eg->Set("GS0", gs);
        res->Set("ExtGState", eg);
        c += "/GS0 gs\n" + Rg(col, false);
      } else c += Rg(col, true);
      for (size_t i = 0; i + 7 < q.size(); i += 8) {
        double p[4][2];
        for (int k2 = 0; k2 < 4; k2++) xf.D(q[i + k2 * 2], q[i + k2 * 2 + 1], p[k2][0], p[k2][1]);
        // p0 = top-left, p1 = top-right, p2 = bottom-left, p3 = bottom-right (Acrobat order)
        double h = std::hypot(p[2][0] - p[0][0], p[2][1] - p[0][1]);
        if (k == AnnotKind::Highlight) {
          c += Pt(p[0][0], p[0][1]) + " m " + Pt(p[1][0], p[1][1]) + " l " + Pt(p[3][0], p[3][1]) + " l " + Pt(p[2][0], p[2][1]) + " l h f\n";
        } else {
          double t = k == AnnotKind::StrikeOut ? 0.52 : 0.88;
          double ax = p[0][0] + (p[2][0] - p[0][0]) * t, ay = p[0][1] + (p[2][1] - p[0][1]) * t;
          double bx = p[1][0] + (p[3][0] - p[1][0]) * t, by = p[1][1] + (p[3][1] - p[1][1]) * t;
          double w = std::max(0.5, h / 14);
          c += Num(w, 2) + " w\n";
          if (k == AnnotKind::Squiggly) {
            double len = std::hypot(bx - ax, by - ay);
            int n = std::max(2, (int)(len / (w * 3)));
            double nx = (p[2][0] - p[0][0]) / (h > 0 ? h : 1), ny = (p[2][1] - p[0][1]) / (h > 0 ? h : 1);
            for (int s = 0; s <= n; s++) {
              double f = (double)s / n, off = (s % 2 ? -1 : 1) * w;
              c += Pt(ax + (bx - ax) * f + nx * off, ay + (by - ay) * f + ny * off) + (s ? " l\n" : " m\n");
            }
            c += "S\n";
          } else c += Pt(ax, ay) + " m " + Pt(bx, by) + " l S\n";
        }
      }
      break;
    }
    case AnnotKind::Ink: {
      if (!hasC) col = RGB(220, 30, 30);
      float w = BorderWidth(doc, a, 1);
      c += Rg(col, true) + Num(w, 2) + " w 1 J 1 j\n";
      P il = doc.Resolve(a->Get("InkList"));
      if (il && il->t == T::Array) {
        for (auto& s : il->a) {
          std::vector<double> v = Nums(doc, s);
          for (size_t i = 0; i + 1 < v.size(); i += 2) {
            double x, y;
            xf.D(v[i], v[i + 1], x, y);
            c += Pt(x, y) + (i ? " l\n" : " m\n");
            if (v.size() == 2) c += Pt(x + 0.01, y) + " l\n";
          }
          c += "S\n";
        }
      }
      break;
    }
    case AnnotKind::Square: case AnnotKind::Circle: {
      if (!hasC) col = RGB(220, 30, 30);
      float w = BorderWidth(doc, a, 1);
      bool hasFill;
      COLORREF fill = ColorOf(doc, a->Get("IC"), &hasFill);
      RectF in = dr;
      in.Inflate(-w / 2, -w / 2);
      if (in.Width < 0.1f) in.Width = 0.1f;
      if (in.Height < 0.1f) in.Height = 0.1f;
      c += Rg(col, true) + Num(w, 2) + " w\n";
      if (hasFill) c += Rg(fill, false);
      if (k == AnnotKind::Square) c += Pt(in.X, in.Y) + " " + Num(in.Width, 2) + " " + Num(in.Height, 2) + " re\n";
      else {
        const double kk = 0.5523;
        double cx = in.X + in.Width / 2, cy = in.Y + in.Height / 2, rx = in.Width / 2, ry = in.Height / 2;
        c += Pt(cx + rx, cy) + " m\n";
        c += Pt(cx + rx, cy + ry * kk) + " " + Pt(cx + rx * kk, cy + ry) + " " + Pt(cx, cy + ry) + " c\n";
        c += Pt(cx - rx * kk, cy + ry) + " " + Pt(cx - rx, cy + ry * kk) + " " + Pt(cx - rx, cy) + " c\n";
        c += Pt(cx - rx, cy - ry * kk) + " " + Pt(cx - rx * kk, cy - ry) + " " + Pt(cx, cy - ry) + " c\n";
        c += Pt(cx + rx * kk, cy - ry) + " " + Pt(cx + rx, cy - ry * kk) + " " + Pt(cx + rx, cy) + " c h\n";
      }
      c += hasFill ? "B\n" : "S\n";
      break;
    }
    case AnnotKind::FreeText: {
      PdfMark m;
      m.kind = PdfMark::Text;
      m.font = L"Microsoft YaHei";
      m.size = 12;
      m.color = RGB(0, 0, 0);
      ParseStyle(doc, a, m.font, m.size, m.color);
      m.text = Str(doc, a->Get("Contents"));
      for (auto& ch : m.text) if (ch == L'\r') ch = L'\n';
      float w = BorderWidth(doc, a, 0);
      bool hasFill;
      COLORREF fill = ColorOf(doc, a->Get("C"), &hasFill);  // FreeText /C is the background
      if (hasFill) c += Rg(fill, false) + Pt(dr.X, dr.Y) + " " + Num(dr.Width, 2) + " " + Num(dr.Height, 2) + " re f\n";
      if (w > 0) c += "0 0 0 RG " + Num(w, 2) + " w " + Pt(dr.X + w / 2, dr.Y + w / 2) + " " + Num(dr.Width - w, 2) + " " + Num(dr.Height - w, 2) + " re S\n";
      m.x = dr.X + 2 + w;
      m.y = dr.Y + 1 + w;
      std::string path = TextMarkPath(m);
      if (!path.empty()) c += "q " + Pt(dr.X, dr.Y) + " " + Num(dr.Width, 2) + " " + Num(dr.Height, 2) + " re W n\n" + Rg(m.color, false) + path + "f\nQ\n";
      break;
    }
    case AnnotKind::Note: {
      if (!hasC) col = RGB(255, 210, 0);
      double x = dr.X, y = dr.Y, s = std::min(dr.Width, dr.Height);
      double k2 = s / 20;
      auto P2 = [&](double u, double v) { return Pt(x + u * k2, y + v * k2); };
      c += Rg(col, false) + "0.25 0.25 0.25 RG " + Num(0.8 * k2, 2) + " w 1 j\n";
      c += P2(1.5, 1.5) + " m " + P2(18.5, 1.5) + " l " + P2(18.5, 13.5) + " l " + P2(9, 13.5) + " l " + P2(5, 18) + " l " + P2(5.5, 13.5) + " l " + P2(1.5, 13.5) + " l h B\n";
      c += Num(1.0 * k2, 2) + " w " + P2(4.5, 5) + " m " + P2(15.5, 5) + " l " + P2(4.5, 7.7) + " m " + P2(15.5, 7.7) + " l " + P2(4.5, 10.4) + " m " + P2(12, 10.4) + " l S\n";
      break;
    }
    default: return false;
  }
  P n = FormStream(doc, c, bbox, xf.MatrixArr(), res);
  P ap = pdf::MakeDict();
  ap->Set("N", n);
  a->Set("AP", ap);
  return true;
}

}  // namespace

// ---------------------------------------------------------------- misc helpers

std::wstring CurrentUserName() {
  wchar_t b[256];
  DWORD n = 256;
  if (GetUserNameW(b, &n) && n > 1) return b;
  return L"QCOM-SmartDesk";
}

std::string PdfDateNow() {
  time_t now = time(nullptr);
  struct tm lt;
  localtime_s(&lt, &now);
  long tz = 0;
  _get_timezone(&tz);
  long off = -tz / 60;  // minutes east of UTC
  char b[64];
  snprintf(b, sizeof(b), "D:%04d%02d%02d%02d%02d%02d%c%02ld'%02ld'", lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday, lt.tm_hour, lt.tm_min, lt.tm_sec,
           off >= 0 ? '+' : '-', labs(off) / 60, labs(off) % 60);
  return b;
}

std::wstring FormatPdfDate(const std::wstring& d0) {
  std::wstring d = d0;
  if (d.rfind(L"D:", 0) == 0) d = d.substr(2);
  if (d.size() < 8) return d0;
  std::wstring o = d.substr(0, 4) + L"-" + d.substr(4, 2) + L"-" + d.substr(6, 2);
  if (d.size() >= 12) o += L" " + d.substr(8, 2) + L":" + d.substr(10, 2);
  return o;
}

std::wstring AnnotKindName(const AnnotInfo& a) {
  switch (a.kind) {
    case AnnotKind::Highlight: return tr(L"Highlight", L"高亮");
    case AnnotKind::Underline: return tr(L"Underline", L"下划线");
    case AnnotKind::StrikeOut: return tr(L"Strikethrough", L"删除线");
    case AnnotKind::Squiggly: return tr(L"Squiggly", L"波浪线");
    case AnnotKind::Note: return tr(L"Note", L"便笺");
    case AnnotKind::Ink: return tr(L"Drawing", L"手绘");
    case AnnotKind::Square: return tr(L"Rectangle", L"矩形");
    case AnnotKind::Circle: return tr(L"Oval", L"椭圆");
    case AnnotKind::FreeText: return tr(L"Text Box", L"文本框");
    default: return U16(a.subtype);
  }
}

// ---------------------------------------------------------------- annotations

std::vector<AnnotInfo> ListAnnots(pdf::Document& doc, const pdf::Page& pg) {
  std::vector<AnnotInfo> out;
  P arr = doc.Resolve(pg.dict->Get("Annots"));
  if (!arr || arr->t != T::Array) return out;
  Xf xf = GetXf(doc, pg);
  for (size_t i = 0; i < arr->a.size(); i++) {
    P ref = arr->a[i];
    P a = doc.Resolve(ref);
    if (!a || !a->IsDict()) continue;
    AnnotInfo info;
    info.num = ref && ref->t == T::Ref ? ref->num : 0;
    info.index = (int)i;
    info.subtype = NameOf(doc, a->Get("Subtype"));
    if (info.subtype == "Popup") continue;
    info.kind = KindOf(info.subtype);
    info.widget = info.subtype == "Widget";
    info.link = info.subtype == "Link";
    info.contents = Str(doc, a->Get("Contents"));
    info.author = Str(doc, a->Get("T"));
    info.date = Str(doc, a->Get("M"));
    if (info.date.empty()) info.date = Str(doc, a->Get("CreationDate"));
    info.color = ColorOf(doc, a->Get(info.kind == AnnotKind::FreeText ? "DA" : "C"), &info.hasColor);
    if (info.kind == AnnotKind::FreeText) { std::wstring f; float s = 12; info.color = RGB(0, 0, 0); ParseStyle(doc, a, f, s, info.color); info.hasColor = true; }
    info.rect = DispRect(xf, Nums(doc, a->Get("Rect")));
    std::vector<double> q = Nums(doc, a->Get("QuadPoints"));
    for (size_t k = 0; k + 7 < q.size(); k += 8) {
      double x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
      for (int j = 0; j < 4; j++) {
        double x, y;
        xf.D(q[k + j * 2], q[k + j * 2 + 1], x, y);
        x0 = std::min(x0, x); y0 = std::min(y0, y); x1 = std::max(x1, x); y1 = std::max(y1, y);
      }
      info.quads.push_back(RectF((float)x0, (float)y0, (float)(x1 - x0), (float)(y1 - y0)));
    }
    P fl = doc.Resolve(a->Get("F"));
    int flags = fl && fl->t == T::Num ? (int)fl->n : 0;
    info.hidden = (flags & 2) || (flags & 32);
    info.editable = info.kind != AnnotKind::Other && info.num > 0;
    out.push_back(info);
  }
  return out;
}

bool HitAnnot(const AnnotInfo& a, float x, float y, float tol) {
  if (!a.quads.empty()) {
    for (auto r : a.quads) { r.Inflate(tol, tol); if (r.Contains(x, y)) return true; }
    return false;
  }
  RectF r = a.rect;
  r.Inflate(tol, tol);
  return r.Contains(x, y);
}

int AddAnnot(pdf::Document& doc, pdf::Page& pg, const NewAnnot& na) {
  Xf xf = GetXf(doc, pg);
  P a = pdf::MakeDict();
  a->Set("Type", pdf::MakeName("Annot"));
  const char* st = "Highlight";
  switch (na.kind) {
    case AnnotKind::Highlight: st = "Highlight"; break;
    case AnnotKind::Underline: st = "Underline"; break;
    case AnnotKind::StrikeOut: st = "StrikeOut"; break;
    case AnnotKind::Squiggly: st = "Squiggly"; break;
    case AnnotKind::Note: st = "Text"; break;
    case AnnotKind::Ink: st = "Ink"; break;
    case AnnotKind::Square: st = "Square"; break;
    case AnnotKind::Circle: st = "Circle"; break;
    case AnnotKind::FreeText: st = "FreeText"; break;
    default: return 0;
  }
  a->Set("Subtype", pdf::MakeName(st));
  RectF rect = na.rect;
  if (!na.quads.empty()) {
    std::vector<double> q;
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (auto& r : na.quads) {
      double pts[4][2] = {{r.X, r.Y}, {r.X + r.Width, r.Y}, {r.X, r.Y + r.Height}, {r.X + r.Width, r.Y + r.Height}};
      for (auto& p : pts) { double X, Y; xf.U(p[0], p[1], X, Y); q.push_back(X); q.push_back(Y); }
      x0 = std::min(x0, r.X); y0 = std::min(y0, r.Y); x1 = std::max(x1, r.X + r.Width); y1 = std::max(y1, r.Y + r.Height);
    }
    a->Set("QuadPoints", NumArr(q));
    rect = RectF(x0, y0, x1 - x0, y1 - y0);
    rect.Inflate(1, 1);
  }
  if (na.kind == AnnotKind::Ink) {
    std::vector<P> list;
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (auto& s : na.ink) {
      std::vector<double> v;
      for (auto& p : s) {
        double X, Y;
        xf.U(p.X, p.Y, X, Y);
        v.push_back(X);
        v.push_back(Y);
        x0 = std::min(x0, p.X); y0 = std::min(y0, p.Y); x1 = std::max(x1, p.X); y1 = std::max(y1, p.Y);
      }
      if (!v.empty()) list.push_back(NumArr(v));
    }
    if (list.empty()) return 0;
    a->Set("InkList", pdf::MakeArr(list));
    rect = RectF(x0, y0, x1 - x0, y1 - y0);
    rect.Inflate(na.width / 2 + 1, na.width / 2 + 1);
  }
  if (na.kind == AnnotKind::Note) rect = RectF(na.rect.X, na.rect.Y, 20, 20);
  a->Set("Rect", NumArr(UserRect(xf, rect)));
  if (na.kind == AnnotKind::FreeText) {
    char da[96];
    snprintf(da, sizeof(da), "/Helv %s Tf %s %s %s rg", Num(na.fontSize, 2).c_str(), Num(GetRValue(na.color) / 255.0).c_str(), Num(GetGValue(na.color) / 255.0).c_str(), Num(GetBValue(na.color) / 255.0).c_str());
    a->Set("DA", pdf::MakeStr(da));
    a->Set("DS", pdf::MakeTextString(L"font: " + U16(Num(na.fontSize, 2)) + L"pt '" + na.font + L"'; color:#" + ColorHex(na.color)));
    P bs = pdf::MakeDict();
    bs->Set("W", pdf::MakeInt(0));
    a->Set("BS", bs);
    a->Set("Q", pdf::MakeInt(0));
    a->Set("IT", pdf::MakeName("FreeTextTypewriter"));
  } else {
    a->Set("C", ColorArr(na.color));
  }
  if (na.kind == AnnotKind::Ink || na.kind == AnnotKind::Square || na.kind == AnnotKind::Circle) {
    P bs = pdf::MakeDict();
    bs->Set("W", pdf::MakeReal(na.width));
    bs->Set("S", pdf::MakeName("S"));
    a->Set("BS", bs);
  }
  if (na.kind == AnnotKind::Note) { a->Set("Name", pdf::MakeName("Comment")); a->Set("Open", pdf::MakeBool(false)); }
  a->Set("F", pdf::MakeInt(4));
  a->Set("Contents", pdf::MakeTextString(na.text));
  a->Set("T", pdf::MakeTextString(na.author.empty() ? CurrentUserName() : na.author));
  std::string now = PdfDateNow();
  a->Set("M", pdf::MakeStr(now));
  a->Set("CreationDate", pdf::MakeStr(now));
  {
    char nm[40];
    snprintf(nm, sizeof(nm), "qcsd-%08x-%04x", (unsigned)time(nullptr), (unsigned)(GetTickCount() & 0xFFFF));
    static int seq = 0;
    a->Set("NM", pdf::MakeStr(std::string(nm) + "-" + std::to_string(++seq)));
  }
  if (pg.orig) a->Set("P", pdf::MakeRef(pg.orig));
  BuildAP(doc, xf, a);
  int num = doc.AddObj(a);
  std::vector<P> extra = {pdf::MakeRef(num)};
  if (na.kind == AnnotKind::Note) {
    P pop = pdf::MakeDict();
    pop->Set("Type", pdf::MakeName("Annot"));
    pop->Set("Subtype", pdf::MakeName("Popup"));
    RectF pr(rect.X + 24, rect.Y, 180, 110);
    pop->Set("Rect", NumArr(UserRect(xf, pr)));
    pop->Set("Parent", pdf::MakeRef(num));
    pop->Set("Open", pdf::MakeBool(false));
    pop->Set("F", pdf::MakeInt(28));
    int pn = doc.AddObj(pop);
    a->Set("Popup", pdf::MakeRef(pn));
    extra.push_back(pdf::MakeRef(pn));
  }
  P d = pdf::Clone(pg.dict);
  P old = doc.Resolve(d->Get("Annots"));
  std::vector<P> items = old && old->t == T::Array ? old->a : std::vector<P>();
  for (auto& e : extra) items.push_back(e);
  d->Set("Annots", pdf::MakeArr(items));
  pg.dict = d;
  return num;
}

bool DeleteAnnot(pdf::Document& doc, pdf::Page& pg, int num, int index) {
  P old = doc.Resolve(pg.dict->Get("Annots"));
  if (!old || old->t != T::Array) return false;
  int popup = 0;
  if (num) { P a = doc.GetObj(num); P pp = a && a->IsDict() ? a->Get("Popup") : nullptr; if (pp && pp->t == T::Ref) popup = pp->num; }
  std::vector<P> items;
  bool removed = false;
  for (size_t i = 0; i < old->a.size(); i++) {
    P r = old->a[i];
    bool del = num ? (r && r->t == T::Ref && (r->num == num || (popup && r->num == popup))) : (int)i == index;
    if (!del && num && r) {  // pop-ups pointing at the deleted annotation
      P x = doc.Resolve(r);
      P par = x && x->IsDict() ? x->Get("Parent") : nullptr;
      if (par && par->t == T::Ref && par->num == num && NameOf(doc, x->Get("Subtype")) == "Popup") del = true;
    }
    if (del) removed = true;
    else items.push_back(r);
  }
  if (!removed) return false;
  P d = pdf::Clone(pg.dict);
  d->Set("Annots", pdf::MakeArr(items));
  pg.dict = d;
  return true;
}

static P Editable(pdf::Document& doc, int num) {
  if (num <= 0) return nullptr;
  P a = doc.GetObj(num);
  if (!a || !a->IsDict()) return nullptr;
  P c = pdf::Clone(a);
  c->t = T::Dict;
  return c;
}

static void Touch(const P& a) { a->Set("M", pdf::MakeStr(PdfDateNow())); }

bool MoveAnnot(pdf::Document& doc, const pdf::Page& pg, int num, float dx, float dy) {
  P a = Editable(doc, num);
  if (!a) return false;
  Xf xf = GetXf(doc, pg);
  double ux = dx * xf.a + dy * xf.c, uy = dx * xf.b + dy * xf.d;
  auto shift = [&](const char* key) {
    P v = doc.Resolve(a->Get(key));
    if (!v || v->t != T::Array) return;
    bool nested = !v->a.empty() && doc.Resolve(v->a[0]) && doc.Resolve(v->a[0])->t == T::Array;
    if (nested) {
      std::vector<P> outer;
      for (auto& s : v->a) {
        std::vector<double> n = Nums(doc, s);
        for (size_t i = 0; i + 1 < n.size(); i += 2) { n[i] += ux; n[i + 1] += uy; }
        outer.push_back(NumArr(n));
      }
      a->Set(key, pdf::MakeArr(outer));
    } else {
      std::vector<double> n = Nums(doc, v);
      for (size_t i = 0; i + 1 < n.size(); i += 2) { n[i] += ux; n[i + 1] += uy; }
      a->Set(key, NumArr(n));
    }
  };
  for (const char* k : {"Rect", "QuadPoints", "InkList", "Vertices", "L", "CL"}) shift(k);
  if (KindOf(NameOf(doc, a->Get("Subtype"))) != AnnotKind::Other) BuildAP(doc, xf, a);
  Touch(a);
  doc.SetObj(num, a);
  // keep the pop-up next to its note
  P pp = a->Get("Popup");
  if (pp && pp->t == T::Ref) {
    P p = Editable(doc, pp->num);
    if (p) {
      std::vector<double> n = Nums(doc, p->Get("Rect"));
      if (n.size() >= 4) { n[0] += ux; n[2] += ux; n[1] += uy; n[3] += uy; p->Set("Rect", NumArr(n)); doc.SetObj(pp->num, p); }
    }
  }
  return true;
}

bool ResizeAnnot(pdf::Document& doc, const pdf::Page& pg, int num, const RectF& r) {
  P a = Editable(doc, num);
  if (!a) return false;
  AnnotKind k = KindOf(NameOf(doc, a->Get("Subtype")));
  if (k != AnnotKind::Square && k != AnnotKind::Circle && k != AnnotKind::FreeText) return false;
  Xf xf = GetXf(doc, pg);
  a->Set("Rect", NumArr(UserRect(xf, r)));
  BuildAP(doc, xf, a);
  Touch(a);
  doc.SetObj(num, a);
  return true;
}

bool SetAnnotContents(pdf::Document& doc, const pdf::Page& pg, int num, const std::wstring& text) {
  P a = Editable(doc, num);
  if (!a) return false;
  a->Set("Contents", pdf::MakeTextString(text));
  if (KindOf(NameOf(doc, a->Get("Subtype"))) == AnnotKind::FreeText) {
    a->Erase("RC");  // rich text would override the plain contents in other editors
    BuildAP(doc, GetXf(doc, pg), a);
  }
  Touch(a);
  doc.SetObj(num, a);
  return true;
}

bool SetAnnotColor(pdf::Document& doc, const pdf::Page& pg, int num, COLORREF c) {
  P a = Editable(doc, num);
  if (!a) return false;
  AnnotKind k = KindOf(NameOf(doc, a->Get("Subtype")));
  if (k == AnnotKind::Other) return false;
  if (k == AnnotKind::FreeText) {
    std::wstring font = L"Microsoft YaHei";
    float size = 12;
    COLORREF old = 0;
    ParseStyle(doc, a, font, size, old);
    char da[96];
    snprintf(da, sizeof(da), "/Helv %s Tf %s %s %s rg", Num(size, 2).c_str(), Num(GetRValue(c) / 255.0).c_str(), Num(GetGValue(c) / 255.0).c_str(), Num(GetBValue(c) / 255.0).c_str());
    a->Set("DA", pdf::MakeStr(da));
    a->Set("DS", pdf::MakeTextString(L"font: " + U16(Num(size, 2)) + L"pt '" + font + L"'; color:#" + ColorHex(c)));
    a->Erase("RC");
  } else a->Set("C", ColorArr(c));
  BuildAP(doc, GetXf(doc, pg), a);
  Touch(a);
  doc.SetObj(num, a);
  return true;
}

void FreeTextStyle(pdf::Document& doc, int num, std::wstring& font, float& size, COLORREF& color) {
  font = L"Microsoft YaHei";
  size = 12;
  color = RGB(0, 0, 0);
  P a = num > 0 ? doc.GetObj(num) : nullptr;
  if (a && a->IsDict()) ParseStyle(doc, a, font, size, color);
}

int FlattenAnnots(pdf::Document& doc, pdf::Page& pg) {
  P arr = doc.Resolve(pg.dict->Get("Annots"));
  if (!arr || arr->t != T::Array) return 0;
  std::string content;
  std::vector<std::pair<std::string, std::pair<std::string, P>>> res;
  std::set<int> removed;
  std::vector<P> keep;
  int count = 0;
  for (auto& ref : arr->a) {
    P a = doc.Resolve(ref);
    std::string st = a && a->IsDict() ? NameOf(doc, a->Get("Subtype")) : "";
    if (!a || !a->IsDict() || st == "Link" || st == "Widget" || st == "Popup") { keep.push_back(ref); continue; }
    P fl = doc.Resolve(a->Get("F"));
    int flags = fl && fl->t == T::Num ? (int)fl->n : 0;
    if (ref && ref->t == T::Ref) removed.insert(ref->num);
    if (flags & (2 | 32)) continue;  // hidden / no-view: just dropped
    P ap = doc.Resolve(a->Get("AP"));
    P n = ap && ap->IsDict() ? ap->Get("N") : nullptr;
    P nr = doc.Resolve(n);
    if (nr && nr->t == T::Dict) {  // appearance states
      std::string as = NameOf(doc, a->Get("AS"));
      n = as.empty() ? nullptr : nr->Get(as);
      nr = doc.Resolve(n);
    }
    if (!nr || nr->t != T::Stream) continue;
    std::vector<double> rect = Nums(doc, a->Get("Rect")), bbox = Nums(doc, nr->Get("BBox")), m = Nums(doc, nr->Get("Matrix"));
    if (rect.size() < 4 || bbox.size() < 4) continue;
    if (m.size() < 6) m = {1, 0, 0, 1, 0, 0};
    double bx0 = 1e18, by0 = 1e18, bx1 = -1e18, by1 = -1e18;
    double cs[4][2] = {{bbox[0], bbox[1]}, {bbox[2], bbox[1]}, {bbox[0], bbox[3]}, {bbox[2], bbox[3]}};
    for (auto& p : cs) {
      double X = m[0] * p[0] + m[2] * p[1] + m[4], Y = m[1] * p[0] + m[3] * p[1] + m[5];
      bx0 = std::min(bx0, X); by0 = std::min(by0, Y); bx1 = std::max(bx1, X); by1 = std::max(by1, Y);
    }
    double rx0 = std::min(rect[0], rect[2]), ry0 = std::min(rect[1], rect[3]), rx1 = std::max(rect[0], rect[2]), ry1 = std::max(rect[1], rect[3]);
    double sx = bx1 > bx0 ? (rx1 - rx0) / (bx1 - bx0) : 1, sy = by1 > by0 ? (ry1 - ry0) / (by1 - by0) : 1;
    std::string name = doc.NewResName(pg, "XObject", "QcsdAn");
    res.push_back({"XObject", {name, n && n->t == T::Ref ? n : doc.Ref(nr)}});
    content += "q " + Num(sx, 5) + " 0 0 " + Num(sy, 5) + " " + Num(rx0 - bx0 * sx, 3) + " " + Num(ry0 - by0 * sy, 3) + " cm /" + name + " Do Q\n";
    count++;
  }
  std::vector<P> items;
  for (auto& ref : keep) {
    P x = doc.Resolve(ref);
    P par = x && x->IsDict() ? x->Get("Parent") : nullptr;
    if (par && par->t == T::Ref && removed.count(par->num) && NameOf(doc, x->Get("Subtype")) == "Popup") continue;
    items.push_back(ref);
  }
  if (!content.empty()) doc.AppendContent(pg, content, res);
  P d = pdf::Clone(pg.dict);
  if (items.empty()) d->Erase("Annots");
  else d->Set("Annots", pdf::MakeArr(items));
  pg.dict = d;
  return count;
}

// ---------------------------------------------------------------- forms

namespace {

P Inherited(pdf::Document& doc, const P& field, const char* key) {
  P f = field;
  for (int i = 0; f && f->IsDict() && i < 32; i++) {
    if (P v = f->Get(key)) return doc.Resolve(v);
    f = doc.Resolve(f->Get("Parent"));
  }
  return nullptr;
}

std::wstring FullName(pdf::Document& doc, const P& field) {
  std::wstring n;
  P f = field;
  for (int i = 0; f && f->IsDict() && i < 32; i++) {
    P t = doc.Resolve(f->Get("T"));
    if (t && t->t == T::Str) n = n.empty() ? pdf::DecodeTextString(t->s) : pdf::DecodeTextString(t->s) + L"." + n;
    f = doc.Resolve(f->Get("Parent"));
  }
  return n;
}

struct DaInfo { std::string font = "Helv"; float size = 0; COLORREF color = 0; };
DaInfo ParseDA(const std::string& da) {
  DaInfo d;
  pdf::ParseContent(da, [&](const std::string& op, std::vector<P>& a) {
    std::vector<double> v;
    for (auto& x : a) if (x->t == T::Num) v.push_back(x->n);
    auto b = [](double x) { return (BYTE)std::lround(std::clamp(x, 0.0, 1.0) * 255); };
    if (op == "Tf" && a.size() >= 2) { if (a[0]->t == T::Name) d.font = a[0]->s; if (a[1]->t == T::Num) d.size = (float)a[1]->n; }
    else if (op == "rg" && v.size() >= 3) d.color = RGB(b(v[0]), b(v[1]), b(v[2]));
    else if (op == "g" && v.size() >= 1) d.color = RGB(b(v[0]), b(v[0]), b(v[0]));
    else if (op == "k" && v.size() >= 4) d.color = RGB(b((1 - v[0]) * (1 - v[3])), b((1 - v[1]) * (1 - v[3])), b((1 - v[2]) * (1 - v[3])));
  });
  return d;
}

std::string OnState(pdf::Document& doc, const P& widget) {
  P ap = doc.Resolve(widget->Get("AP"));
  for (const char* k : {"N", "D"}) {
    P n = ap && ap->IsDict() ? doc.Resolve(ap->Get(k)) : nullptr;
    if (n && n->t == T::Dict) for (auto& kv : n->d) if (kv.first != "Off") return kv.first;
  }
  return "";
}

std::string Latin(const std::wstring& s, bool& ok) {
  std::string o;
  ok = true;
  for (wchar_t c : s) {
    int code = pdf::WinAnsiCode(c);
    if (!code) { ok = false; return o; }
    o += (char)code;
  }
  return o;
}

std::string LitStr(const std::string& s) {
  std::string o = "(";
  for (char c : s) {
    if (c == '(' || c == ')' || c == '\\') { o += '\\'; o += c; }
    else if (c == '\r') o += "\\r";
    else if (c == '\n') o += "\\n";
    else o += c;
  }
  return o + ")";
}

// Text layout and drawing inside a field box (form space: origin bottom-left, y up).
struct FieldText {
  pdf::Document& doc;
  P font;              // font dictionary used with real text (nullptr: draw outlines)
  std::string fontName;
  std::string base;    // BaseFont for widths
  std::vector<double> widths;
  int firstChar = 0;
  float size = 12;
  COLORREF color = 0;

  explicit FieldText(pdf::Document& d) : doc(d) {}
  double W(wchar_t c) const {
    int code = pdf::WinAnsiCode(c);
    if (!widths.empty() && code >= firstChar && code - firstChar < (int)widths.size()) return widths[code - firstChar];
    return pdf::StdFontWidth(base, c);
  }
  double Width(const std::wstring& s) const { double w = 0; for (wchar_t c : s) w += W(c); return w * size / 1000; }
  // draws one line with its baseline at y, starting at x
  std::string Line(const std::wstring& text, double x, double y, double boxH) {
    bool ok;
    std::string enc = Latin(text, ok);
    if (font && ok) return "BT /" + fontName + " " + Num(size, 2) + " Tf " + Rg(color, false) + Pt(x, y) + " Td " + LitStr(enc) + " Tj ET\n";
    PdfMark m;
    m.kind = PdfMark::Text;
    m.font = L"Microsoft YaHei";
    for (wchar_t c : text) if (c >= 0x2E80) { m.font = L"Microsoft YaHei"; break; }
    if (m.font == L"Microsoft YaHei" && FontInstalled(L"Arial")) {
      bool cjk = false;
      for (wchar_t c : text) if (c >= 0x2E80) cjk = true;
      if (!cjk) m.font = L"Arial";
    }
    m.size = size;
    m.text = text;
    m.color = color;
    float asc = TextMarkAscent(m);
    m.x = (float)x;
    m.y = (float)(boxH - y) - asc * size;  // flipped space: y down from the top of the box
    std::string path = TextMarkPath(m);
    if (path.empty()) return "";
    return "q 1 0 0 -1 0 " + Num(boxH, 3) + " cm " + Rg(color, false) + path + "f Q\n";
  }
};

void SetupFont(pdf::Document& doc, FieldText& ft, const P& acro, const DaInfo& da) {
  ft.fontName = da.font.empty() ? "Helv" : da.font;
  P dr = acro ? doc.Resolve(acro->Get("DR")) : nullptr;
  P fonts = dr && dr->IsDict() ? doc.Resolve(dr->Get("Font")) : nullptr;
  P fref = fonts && fonts->IsDict() ? fonts->Get(ft.fontName) : nullptr;
  P f = doc.Resolve(fref);
  bool simple = false;
  if (f && f->IsDict()) {
    std::string st = NameOf(doc, f->Get("Subtype"));
    P enc = doc.Resolve(f->Get("Encoding"));
    bool encOk = !enc || (enc->t == T::Name && enc->s == "WinAnsiEncoding");
    if ((st == "Type1" || st == "TrueType") && encOk) simple = true;
    ft.base = NameOf(doc, f->Get("BaseFont"));
    P fc = doc.Resolve(f->Get("FirstChar"));
    if (fc && fc->t == T::Num) ft.firstChar = (int)fc->n;
    ft.widths = Nums(doc, f->Get("Widths"));
  }
  if (simple) ft.font = fref;
  else if (!f) {
    P h = pdf::MakeDict();
    h->Set("Type", pdf::MakeName("Font"));
    h->Set("Subtype", pdf::MakeName("Type1"));
    h->Set("BaseFont", pdf::MakeName("Helvetica"));
    h->Set("Encoding", pdf::MakeName("WinAnsiEncoding"));
    ft.font = doc.Ref(h);
    ft.base = "Helvetica";
    ft.widths.clear();
  } else ft.font = nullptr;  // composite / custom-encoded font: outlines
}

std::vector<std::wstring> Wrap(const FieldText& ft, const std::wstring& text, double maxW) {
  std::vector<std::wstring> lines;
  std::wstring para;
  auto flush = [&](const std::wstring& p) {
    std::wstring cur;
    size_t i = 0;
    while (i < p.size()) {
      size_t j = i;
      if (p[i] >= 0x2E80) j = i + 1;
      else { while (j < p.size() && p[j] != L' ' && p[j] < 0x2E80) j++; if (j < p.size() && p[j] == L' ') j++; }
      std::wstring word = p.substr(i, j - i);
      if (!cur.empty() && ft.Width(cur + word) > maxW) { lines.push_back(cur); cur.clear(); }
      cur += word;
      i = j;
    }
    lines.push_back(cur);
  };
  for (wchar_t c : text) {
    if (c == L'\r') continue;
    if (c == L'\n') { flush(para); para.clear(); } else para += c;
  }
  flush(para);
  return lines;
}

std::string BoxDecor(pdf::Document& doc, const P& widget, double w, double h, float& border) {
  P mk = doc.Resolve(widget->Get("MK"));
  std::string c;
  border = BorderWidth(doc, widget, 1);
  bool hasBg = false, hasBc = false;
  COLORREF bg = mk && mk->IsDict() ? ColorOf(doc, mk->Get("BG"), &hasBg) : 0;
  COLORREF bc = mk && mk->IsDict() ? ColorOf(doc, mk->Get("BC"), &hasBc) : 0;
  if (hasBg) c += Rg(bg, false) + "0 0 " + Num(w, 2) + " " + Num(h, 2) + " re f\n";
  if (hasBc && border > 0) c += Rg(bc, true) + Num(border, 2) + " w " + Pt(border / 2, border / 2) + " " + Num(w - border, 2) + " " + Num(h - border, 2) + " re S\n";
  if (!hasBc) border = std::min(border, 1.0f);
  return c;
}

P WidgetForm(pdf::Document& doc, const std::string& content, double w, double h, const FieldText* ft) {
  P res = pdf::MakeDict();
  if (ft && ft->font) {
    P fd = pdf::MakeDict();
    fd->Set(ft->fontName, ft->font);
    res->Set("Font", fd);
  }
  return FormStream(doc, content, {0, 0, w, h}, nullptr, res);
}

void WidgetSize(pdf::Document& doc, const P& widget, double& w, double& h) {
  std::vector<double> r = Nums(doc, widget->Get("Rect"));
  w = r.size() >= 4 ? std::fabs(r[2] - r[0]) : 100;
  h = r.size() >= 4 ? std::fabs(r[3] - r[1]) : 20;
}

// Appearance of a text / choice field widget.
P TextAppearance(pdf::Document& doc, const P& acro, const P& widget, const FormField& f, const std::wstring& value) {
  double w, h;
  WidgetSize(doc, widget, w, h);
  P daS = Inherited(doc, widget, "DA");
  if (!daS && acro) daS = doc.Resolve(acro->Get("DA"));
  DaInfo da = ParseDA(daS && daS->t == T::Str ? daS->s : "/Helv 0 Tf 0 g");
  FieldText ft(doc);
  SetupFont(doc, ft, acro, da);
  ft.color = da.color;
  float border;
  std::string c = BoxDecor(doc, widget, w, h, border);
  double pad = std::max(1.0, (double)border) + 1;
  P qq = Inherited(doc, widget, "Q");
  int q = qq && qq->t == T::Num ? (int)qq->n : 0;
  std::string body;
  if (f.IsList()) {
    ft.size = da.size > 0 ? da.size : 12;
    double lh = ft.size * 1.15, y = h - pad;
    for (auto& o : f.options) {
      if (y - lh < -lh) break;
      if (o.first == value || o.second == value) body += "0.6 0.75 0.86 rg " + Pt(pad, y - lh) + " " + Num(w - 2 * pad, 2) + " " + Num(lh, 2) + " re f\n";
      body += ft.Line(o.second, pad + 1, y - lh + 0.25 * ft.size, h);
      y -= lh;
    }
  } else {
    std::wstring shown = value;
    if (f.IsCombo()) for (auto& o : f.options) if (o.first == value) { shown = o.second; break; }
    if (f.Password()) shown = std::wstring(shown.size(), L'*');
    if (f.Multiline()) {
      ft.size = da.size > 0 ? da.size : 10;
      std::vector<std::wstring> lines = Wrap(ft, shown, w - 2 * pad - 2);
      double lh = ft.size * 1.15, y = h - pad - ft.size * 0.95;
      for (auto& l : lines) {
        double lw = ft.Width(l), x = q == 1 ? (w - lw) / 2 : q == 2 ? w - pad - 1 - lw : pad + 1;
        body += ft.Line(l, x, y, h);
        y -= lh;
        if (y < -lh) break;
      }
    } else {
      float sz = da.size;
      if (sz <= 0) {
        sz = (float)std::max(4.0, std::min(12.0, (h - 2 * pad) / 1.16));
        double tw = ft.Width(shown) / (ft.size > 0 ? ft.size : 1);
        if (tw > 0 && tw * sz > w - 2 * pad - 2) sz = (float)std::max(4.0, (w - 2 * pad - 2) / tw);
      }
      ft.size = sz;
      double lw = ft.Width(shown);
      double x = q == 1 ? (w - lw) / 2 : q == 2 ? w - pad - 1 - lw : pad + 1;
      double y = (h - sz) / 2 + 0.22 * sz;
      if (!shown.empty()) body += ft.Line(shown, x, y, h);
    }
  }
  c += "/Tx BMC q " + Pt(pad, pad) + " " + Num(std::max(0.0, w - 2 * pad), 2) + " " + Num(std::max(0.0, h - 2 * pad), 2) + " re W n\n" + body + "Q EMC\n";
  return WidgetForm(doc, c, w, h, &ft);
}

// Appearance states of a check box / radio button widget that has none.
P ButtonAppearance(pdf::Document& doc, const P& widget, bool radio, const std::string& on) {
  double w, h;
  WidgetSize(doc, widget, w, h);
  float border;
  std::string deco = BoxDecor(doc, widget, w, h, border);
  P daS = doc.Resolve(widget->Get("DA"));
  DaInfo da = ParseDA(daS && daS->t == T::Str ? daS->s : "0 g");
  std::string mark = Rg(da.color, false) + Rg(da.color, true);
  double s = std::min(w, h);
  if (radio) {
    double r = s * 0.25, cx = w / 2, cy = h / 2, k = 0.5523 * r;
    mark += Pt(cx + r, cy) + " m " + Pt(cx + r, cy + k) + " " + Pt(cx + k, cy + r) + " " + Pt(cx, cy + r) + " c " + Pt(cx - k, cy + r) + " " + Pt(cx - r, cy + k) + " " + Pt(cx - r, cy) +
            " c " + Pt(cx - r, cy - k) + " " + Pt(cx - k, cy - r) + " " + Pt(cx, cy - r) + " c " + Pt(cx + k, cy - r) + " " + Pt(cx + r, cy - k) + " " + Pt(cx + r, cy) + " c f\n";
  } else {
    double ox = (w - s) / 2, oy = (h - s) / 2;
    mark += Num(std::max(1.0, s * 0.11), 2) + " w 1 J 1 j " + Pt(ox + s * 0.2, oy + s * 0.52) + " m " + Pt(ox + s * 0.42, oy + s * 0.27) + " l " + Pt(ox + s * 0.8, oy + s * 0.75) + " l S\n";
  }
  P n = pdf::MakeDict();
  n->Set(on, WidgetForm(doc, deco + mark, w, h, nullptr));
  n->Set("Off", WidgetForm(doc, deco, w, h, nullptr));
  return n;
}

}  // namespace

std::vector<FormField> ListFields(pdf::Document& doc, const std::vector<pdf::Page>& pages) {
  std::vector<FormField> out;
  std::map<int, size_t> byNum;
  for (size_t pi = 0; pi < pages.size(); pi++) {
    const pdf::Page& pg = pages[pi];
    P arr = doc.Resolve(pg.dict->Get("Annots"));
    if (!arr || arr->t != T::Array) continue;
    Xf xf = GetXf(doc, pg);
    for (auto& ref : arr->a) {
      if (!ref || ref->t != T::Ref) continue;
      P w = doc.Resolve(ref);
      if (!w || !w->IsDict() || NameOf(doc, w->Get("Subtype")) != "Widget") continue;
      P fieldRef = w->Get("T") ? ref : w->Get("Parent");
      if (!fieldRef || fieldRef->t != T::Ref) fieldRef = ref;
      P field = doc.Resolve(fieldRef);
      if (!field || !field->IsDict()) continue;
      size_t idx;
      auto it = byNum.find(fieldRef->num);
      if (it == byNum.end()) {
        FormField f;
        f.num = fieldRef->num;
        f.name = FullName(doc, field);
        P ft = Inherited(doc, field, "FT");
        f.type = ft && ft->t == T::Name ? ft->s : "";
        P ff = Inherited(doc, field, "Ff");
        f.flags = ff && ff->t == T::Num ? (int)ff->n : 0;
        P v = Inherited(doc, field, "V");
        if (v && v->t == T::Str) f.value = pdf::DecodeTextString(v->s);
        else if (v && v->t == T::Name) f.value = U16(v->s);
        else if (v && v->t == T::Array && !v->a.empty()) { P x = doc.Resolve(v->a[0]); if (x && x->t == T::Str) f.value = pdf::DecodeTextString(x->s); }
        P opt = Inherited(doc, field, "Opt");
        if (opt && opt->t == T::Array) {
          for (auto& o : opt->a) {
            P x = doc.Resolve(o);
            if (x && x->t == T::Str) { std::wstring s = pdf::DecodeTextString(x->s); f.options.push_back({s, s}); }
            else if (x && x->t == T::Array && x->a.size() >= 2) f.options.push_back({Str(doc, x->a[0]), Str(doc, x->a[1])});
          }
        }
        P da = Inherited(doc, field, "DA");
        if (da && da->t == T::Str) { DaInfo d = ParseDA(da->s); f.fontSize = d.size; f.textColor = d.color; }
        P q = Inherited(doc, field, "Q");
        f.quadding = q && q->t == T::Num ? (int)q->n : 0;
        P ml = Inherited(doc, field, "MaxLen");
        f.maxLen = ml && ml->t == T::Num ? (int)ml->n : 0;
        byNum[f.num] = out.size();
        out.push_back(f);
        idx = out.size() - 1;
      } else idx = it->second;
      FormWidget fw;
      fw.num = ref->num;
      fw.page = (int)pi;
      fw.rect = DispRect(xf, Nums(doc, w->Get("Rect")));
      fw.onState = OnState(doc, w);
      if (out[idx].type == "Btn" && out[idx].value.empty()) { std::string as = NameOf(doc, w->Get("AS")); if (!as.empty() && as != "Off") out[idx].value = U16(as); }
      out[idx].widgets.push_back(fw);
    }
  }
  return out;
}

bool SetFieldValue(pdf::Document& doc, const std::vector<pdf::Page>& pages, const FormField& f, const std::wstring& value) {
  (void)pages;
  P field = doc.GetObj(f.num);
  if (!field || !field->IsDict() || f.IsPush() || f.type == "Sig") return false;
  P acroRef = doc.root ? doc.root->Get("AcroForm") : nullptr;
  P acro = doc.Resolve(acroRef);
  // hybrid XFA forms: drop the XFA packet so viewers use the AcroForm values
  if (acro && acro->IsDict() && acro->Get("XFA")) {
    P na = pdf::Clone(acro);
    na->t = T::Dict;
    na->Erase("XFA");
    if (acroRef && acroRef->t == T::Ref) doc.SetObj(acroRef->num, na);
    else { P r = pdf::Clone(doc.root); r->Set("AcroForm", na); doc.root = r; }
    acro = na;
  }
  P nf = pdf::Clone(field);
  nf->t = T::Dict;
  std::string state;
  if (f.IsCheck()) {
    bool on = !value.empty() && value != L"Off" && value != L"off" && value != L"0" && value != L"false";
    state = "Off";
    if (on) { state = f.widgets.empty() || f.widgets[0].onState.empty() ? "Yes" : f.widgets[0].onState; }
    nf->Set("V", pdf::MakeName(state));
  } else if (f.IsRadio()) {
    state = U8(value);
    if (state.empty()) state = "Off";
    nf->Set("V", pdf::MakeName(state));
  } else {
    nf->Set("V", pdf::MakeTextString(value));
    if (f.type == "Ch") nf->Erase("I");
  }
  doc.SetObj(f.num, nf);
  for (auto& fw : f.widgets) {
    P w0 = doc.GetObj(fw.num);
    if (!w0 || !w0->IsDict()) continue;
    P w = pdf::Clone(w0);
    w->t = T::Dict;
    if (f.type == "Btn") {
      std::string on = fw.onState.empty() ? (f.IsCheck() ? state == "Off" ? "Yes" : state : U8(value)) : fw.onState;
      std::string as = state != "Off" && (f.IsCheck() || on == state) ? on : "Off";
      w->Set("AS", pdf::MakeName(as));
      if (fw.onState.empty()) {
        P ap = pdf::MakeDict();
        ap->Set("N", ButtonAppearance(doc, w, f.IsRadio(), on));
        w->Set("AP", ap);
      }
    } else {
      P ap = pdf::MakeDict();
      ap->Set("N", TextAppearance(doc, acro, w, f, value));
      w->Set("AP", ap);
    }
    if (fw.num == f.num) {  // merged field / widget: keep the new value too
      for (auto& kv : nf->d) if (kv.first == "V") w->Set("V", kv.second);
    }
    doc.SetObj(fw.num, w);
  }
  return true;
}

}  // namespace qcsd
