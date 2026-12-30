// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// Chart rendering (GDI+): column, bar, line, pie, area and scatter charts for the grid and for printing.
#include "sheet.h"
#include "../common/gfx.h"
#include <cmath>
#include <algorithm>

namespace qcsd {

int ChartPaletteColor(int i);

namespace {

using namespace Gdiplus;

struct SeriesData {
  std::wstring name;
  std::vector<double> v, x;  // NaN = missing
  COLORREF color;
};

Color C(COLORREF c, BYTE a = 255) { return Color(a, GetRValue(c), GetGValue(c), GetBValue(c)); }

bool HasCjk(const std::wstring& s) {
  for (wchar_t ch : s) if (ch >= 0x2E80) return true;
  return false;
}
const wchar_t* FaceFor(const std::wstring& s) { return HasCjk(s) || IsChinese() ? L"Microsoft YaHei UI" : L"Segoe UI"; }

std::wstring Num(double v, double step) {
  if (fabs(v) < step * 1e-9) v = 0;
  int dec = 0;
  for (double s = step; dec < 6 && fabs(s - floor(s + 1e-9)) > 1e-9; s *= 10) dec++;
  std::wstring f = dec ? L"0." + std::wstring(dec, L'0') : L"0";
  if (fabs(v) >= 1000) f = dec ? L"#,##0." + std::wstring(dec, L'0') : L"#,##0";
  return FormatValue(Value::Number(v), f);
}

// "Nice" axis: min/max/step covering [lo, hi]
void NiceAxis(double lo, double hi, double& mn, double& mx, double& step, bool includeZero = true) {
  if (includeZero) { lo = std::min(lo, 0.0); hi = std::max(hi, 0.0); }
  if (!(hi > lo)) { hi = lo + 1; if (lo > 0 && includeZero) lo = 0; }
  double range = hi - lo, raw = range / 5;
  double mag = pow(10, floor(log10(raw)));
  double f = raw / mag;
  step = (f <= 1 ? 1 : f <= 2 ? 2 : f <= 2.5 ? 2.5 : f <= 5 ? 5 : 10) * mag;
  mn = floor(lo / step + 1e-9) * step;
  mx = ceil(hi / step - 1e-9) * step;
  if (mx <= mn) mx = mn + step;
}

void Text(Graphics& g, const std::wstring& s, float px, bool bold, COLORREF col, const RectF& r, StringAlignment h, StringAlignment v, bool vertical = false) {
  if (s.empty()) return;
  FontFamily fam(FaceFor(s));
  Font f(&fam, std::max(1.0f, px), bold ? FontStyleBold : FontStyleRegular, UnitPixel);
  StringFormat sf;
  sf.SetAlignment(h);
  sf.SetLineAlignment(v);
  sf.SetTrimming(StringTrimmingEllipsisCharacter);
  if (!vertical) sf.SetFormatFlags(StringFormatFlagsNoWrap);
  SolidBrush b(C(col));
  if (vertical) {
    GraphicsState st = g.Save();
    g.TranslateTransform(r.X + r.Width / 2, r.Y + r.Height / 2);
    g.RotateTransform(-90);
    RectF rr(-r.Height / 2, -r.Width / 2, r.Height, r.Width);
    sf.SetFormatFlags(StringFormatFlagsNoWrap);
    g.DrawString(s.c_str(), (INT)s.size(), &f, rr, &sf, &b);
    g.Restore(st);
    return;
  }
  g.DrawString(s.c_str(), (INT)s.size(), &f, r, &sf, &b);
}

float TextW(Graphics& g, const std::wstring& s, float px, bool bold = false) {
  if (s.empty()) return 0;
  FontFamily fam(FaceFor(s));
  Font f(&fam, std::max(1.0f, px), bold ? FontStyleBold : FontStyleRegular, UnitPixel);
  RectF out;
  g.MeasureString(s.c_str(), (INT)s.size(), &f, PointF(0, 0), &out);
  return out.Width;
}

}  // namespace

void DrawChart(HDC hdc, Workbook& wb, int sheet, const Chart& ch, const RECT& rcDev, double scale, const RECT* clipDev) {
  GdiplusStartupOnce();
  Graphics g(hdc);
  g.SetSmoothingMode(SmoothingModeAntiAlias);
  g.SetTextRenderingHint(TextRenderingHintAntiAlias);
  g.SetPageUnit(UnitPixel);
  RectF rc((REAL)rcDev.left, (REAL)rcDev.top, (REAL)(rcDev.right - rcDev.left), (REAL)(rcDev.bottom - rcDev.top));
  RectF outer = rc;
  if (clipDev) {
    RectF c2((REAL)clipDev->left, (REAL)clipDev->top, (REAL)(clipDev->right - clipDev->left), (REAL)(clipDev->bottom - clipDev->top));
    RectF::Intersect(outer, rc, c2);
  }
  g.SetClip(outer);
  float s = (float)scale;
  SolidBrush white(Color(255, 255, 255, 255));
  g.FillRectangle(&white, rc);
  Pen border(Color(255, 217, 217, 217), std::max(1.0f, s));
  g.DrawRectangle(&border, rc.X, rc.Y, rc.Width - 1, rc.Height - 1);
  const COLORREF textCol = RGB(89, 89, 89);
  // ---- data
  std::vector<SeriesData> data;
  std::vector<std::wstring> cats;
  bool scatter = ch.type == CH_SCATTER, pie = ch.type == CH_PIE;
  for (size_t i = 0; i < ch.series.size(); i++) {
    const ChartSeries& cs = ch.series[i];
    SeriesData d;
    d.color = cs.color >= 0 ? (COLORREF)cs.color : (COLORREF)ChartPaletteColor((int)i);
    d.name = cs.name;
    std::vector<Value> nv;
    if (!cs.nameRef.empty() && wb.RefValues(sheet, cs.nameRef, nv) && !nv.empty() && nv[0].t != Value::Empty) d.name = FormatValue(nv[0], L"General");
    if (d.name.empty()) d.name = Fmt(tr(L"Series%d", L"系列%d"), (int)i + 1);
    std::vector<Value> vv;
    if (!cs.valRef.empty() && wb.RefValues(sheet, cs.valRef, vv)) for (auto& v : vv) d.v.push_back(v.t == Value::Num ? v.n : NAN);
    else d.v = cs.cacheVal;
    std::vector<Value> cv;
    bool catOk = !cs.catRef.empty() && wb.RefValues(sheet, cs.catRef, cv);
    if (i == 0 || (scatter)) {
      std::vector<std::wstring> cc;
      std::vector<double> xs;
      if (catOk) {
        for (auto& v : cv) {
          cc.push_back(v.t == Value::Empty ? L"" : wb.styles.empty() ? FormatValue(v, L"General") : FormatValue(v, L"General"));
          xs.push_back(v.t == Value::Num ? v.n : NAN);
        }
      } else {
        cc = cs.cacheCat;
        for (auto& t : cc) xs.push_back(t.empty() ? NAN : _wtof(t.c_str()));
      }
      if (i == 0) cats = cc;
      d.x = xs;
    }
    data.push_back(d);
  }
  size_t n = cats.size();
  for (auto& d : data) n = std::max(n, d.v.size());
  if (cats.size() < n) for (size_t i = cats.size(); i < n; i++) cats.push_back(std::to_wstring(i + 1));
  // ---- layout
  float pad = 8 * s;
  RectF area(rc.X + pad, rc.Y + pad, rc.Width - 2 * pad, rc.Height - 2 * pad);
  float fs = 9 * s * 96 / 72;  // axis/legend text px
  if (!ch.title.empty()) {
    float th = 14 * s * 96 / 72;
    RectF tr(area.X, area.Y, area.Width, th * 1.5f);
    Text(g, ch.title, th, false, textCol, tr, StringAlignmentCenter, StringAlignmentCenter);
    area.Y += th * 1.6f;
    area.Height -= th * 1.6f;
  }
  // legend entries
  std::vector<std::pair<std::wstring, COLORREF>> legend;
  if (pie) {
    for (size_t i = 0; i < n; i++) legend.push_back({cats[i], (COLORREF)(ch.series.size() && ch.series[0].color >= 0 && false ? ch.series[0].color : ChartPaletteColor((int)i))});
  } else for (auto& d : data) legend.push_back({d.name, d.color});
  if (ch.legendPos && !legend.empty()) {
    float sw = fs * 0.9f, gap = fs * 0.5f;
    if (ch.legendPos == 1 || ch.legendPos == 4) {
      float w = 0;
      for (auto& e : legend) w = std::max(w, TextW(g, e.first, fs));
      w = std::min(w + sw + gap * 3, area.Width * 0.4f);
      float lh = fs * 1.5f, total = lh * legend.size();
      float lx = ch.legendPos == 1 ? area.GetRight() - w : area.X, ly = area.Y + std::max(0.0f, (area.Height - total) / 2);
      for (auto& e : legend) {
        SolidBrush b(C(e.second));
        g.FillRectangle(&b, lx + gap, ly + (lh - sw) / 2, sw, sw);
        Text(g, e.first, fs, false, textCol, RectF(lx + gap * 2 + sw, ly, w - sw - gap * 2, lh), StringAlignmentNear, StringAlignmentCenter);
        ly += lh;
      }
      if (ch.legendPos == 1) area.Width -= w; else { area.X += w; area.Width -= w; }
    } else {
      float lh = fs * 1.6f;
      float total = 0;
      std::vector<float> ws;
      for (auto& e : legend) { float w = TextW(g, e.first, fs) + sw + gap * 3; ws.push_back(w); total += w; }
      float lx = area.X + std::max(0.0f, (area.Width - total) / 2), ly = ch.legendPos == 2 ? area.GetBottom() - lh : area.Y;
      for (size_t i = 0; i < legend.size(); i++) {
        SolidBrush b(C(legend[i].second));
        g.FillRectangle(&b, lx + gap, ly + (lh - sw) / 2, sw, sw);
        Text(g, legend[i].first, fs, false, textCol, RectF(lx + gap * 2 + sw, ly, ws[i], lh), StringAlignmentNear, StringAlignmentCenter);
        lx += ws[i];
      }
      if (ch.legendPos == 3) area.Y += lh;
      area.Height -= lh;
    }
  }
  if (area.Width < 20 || area.Height < 20) return;
  // ---- pie
  if (pie) {
    if (data.empty()) return;
    const SeriesData& d = data.front();
    double total{};
    for (double v : d.v) if (!std::isnan(v) && v > 0) total += v;
    float dia = std::min(area.Width, area.Height) * 0.9f;
    RectF pr(area.X + (area.Width - dia) / 2, area.Y + (area.Height - dia) / 2, dia, dia);
    if (total <= 0) return;
    float ang = -90;
    Pen sep(Color(255, 255, 255, 255), std::max(1.0f, 1.5f * s));
    for (size_t i = 0; i < d.v.size(); i++) {
      double v = d.v[i];
      if (std::isnan(v) || v <= 0) continue;
      float sweep = (float)(v / total * 360);
      SolidBrush b(C((COLORREF)ChartPaletteColor((int)i)));
      g.FillPie(&b, pr, ang, sweep);
      g.DrawPie(&sep, pr, ang, sweep);
      // percentage label inside the slice when it is big enough
      if (sweep > 18) {
        double mid = (ang + sweep / 2) * 3.14159265358979 / 180;
        float cx = pr.X + dia / 2 + (float)cos(mid) * dia * 0.32f, cy = pr.Y + dia / 2 + (float)sin(mid) * dia * 0.32f;
        std::wstring t = FormatValue(Value::Number(v / total), L"0%");
        Text(g, t, fs, false, RGB(255, 255, 255), RectF(cx - fs * 3, cy - fs, fs * 6, fs * 2), StringAlignmentCenter, StringAlignmentCenter);
      }
      ang += sweep;
    }
    return;
  }
  // ---- axes ranges
  bool bar = ch.type == CH_BAR;
  bool stacked = ch.grouping >= 1 && !scatter;
  bool percent = ch.grouping == 2;
  double lo = HUGE_VAL, hi = -HUGE_VAL, xlo = HUGE_VAL, xhi = -HUGE_VAL;
  std::vector<double> posSum(n, 0), negSum(n, 0), absSum(n, 0);
  for (auto& d : data)
    for (size_t i = 0; i < d.v.size(); i++) {
      double v = d.v[i];
      if (std::isnan(v)) continue;
      if (v >= 0) posSum[i] += v; else negSum[i] += v;
      absSum[i] += fabs(v);
      lo = std::min(lo, v);
      hi = std::max(hi, v);
      if (scatter) { double xv = i < d.x.size() && !std::isnan(d.x[i]) ? d.x[i] : (double)(i + 1); xlo = std::min(xlo, xv); xhi = std::max(xhi, xv); }
    }
  if (stacked && !scatter) {
    lo = HUGE_VAL; hi = -HUGE_VAL;
    for (size_t i = 0; i < n; i++) {
      if (percent) { lo = std::min(lo, absSum[i] > 0 ? negSum[i] / absSum[i] : 0); hi = std::max(hi, absSum[i] > 0 ? posSum[i] / absSum[i] : 0); }
      else { lo = std::min(lo, negSum[i]); hi = std::max(hi, posSum[i]); }
    }
  }
  if (lo == HUGE_VAL) { lo = 0; hi = 1; }
  double mn, mx, step;
  NiceAxis(lo, hi, mn, mx, step, true);
  if (percent) { mn = std::max(-1.0, mn); mx = std::min(1.0, std::max(mx, 0.0)); if (mx <= mn) mx = 1; step = 0.2; mn = floor(mn / step) * step; mx = ceil(mx / step) * step; }
  double xmn = 0, xmx = 1, xstep = 1;
  if (scatter) { if (xlo == HUGE_VAL) { xlo = 0; xhi = 1; } NiceAxis(xlo, xhi, xmn, xmx, xstep, xlo >= 0 && xlo < (xhi - xlo)); }
  // value label width
  float labW = 0;
  for (double t = mn; t <= mx + step * 0.5; t += step) labW = std::max(labW, TextW(g, percent ? FormatValue(Value::Number(t), L"0%") : Num(t, step), fs));
  float catH = fs * 1.6f;
  RectF plot = area;
  // axis titles
  if (!ch.yTitle.empty()) {
    float tw = fs * 1.6f;
    if (bar) { Text(g, ch.yTitle, fs, true, textCol, RectF(plot.X, plot.GetBottom() - tw, plot.Width, tw), StringAlignmentCenter, StringAlignmentCenter); plot.Height -= tw; }
    else { Text(g, ch.yTitle, fs, true, textCol, RectF(plot.X, plot.Y, tw, plot.Height), StringAlignmentCenter, StringAlignmentCenter, true); plot.X += tw; plot.Width -= tw; }
  }
  if (!ch.xTitle.empty()) {
    float tw = fs * 1.6f;
    if (bar) { Text(g, ch.xTitle, fs, true, textCol, RectF(plot.X, plot.Y, tw, plot.Height), StringAlignmentCenter, StringAlignmentCenter, true); plot.X += tw; plot.Width -= tw; }
    else { Text(g, ch.xTitle, fs, true, textCol, RectF(plot.X, plot.GetBottom() - tw, plot.Width, tw), StringAlignmentCenter, StringAlignmentCenter); plot.Height -= tw; }
  }
  float catW = 0;
  if (bar) for (auto& c : cats) catW = std::max(catW, TextW(g, c, fs));
  catW = std::min(catW + fs * 0.6f, plot.Width * 0.35f);
  if (bar) { plot.X += catW; plot.Width -= catW; plot.Height -= catH; }
  else { plot.X += labW + fs * 0.6f; plot.Width -= labW + fs * 0.6f; plot.Height -= catH; }
  plot.Y += fs * 0.5f;
  plot.Height -= fs * 0.5f;
  plot.Width -= fs * 0.5f;
  if (plot.Width < 10 || plot.Height < 10) return;
  auto valPos = [&](double v) -> float {  // value -> pixel along the value axis
    double t = (v - mn) / (mx - mn);
    return bar ? plot.X + (float)(t * plot.Width) : plot.GetBottom() - (float)(t * plot.Height);
  };
  auto xPos = [&](double v) { return plot.X + (float)((v - xmn) / (xmx - xmn) * plot.Width); };
  // gridlines + value labels
  Pen grid(Color(255, 217, 217, 217), std::max(1.0f, s));
  Pen axis(Color(255, 191, 191, 191), std::max(1.0f, s));
  for (double t = mn; t <= mx + step * 0.5; t += step) {
    float p = valPos(t);
    std::wstring lab = percent ? FormatValue(Value::Number(t), L"0%") : Num(t, step);
    if (bar) {
      if (ch.majorGrid) g.DrawLine(&grid, p, plot.Y, p, plot.GetBottom());
      Text(g, lab, fs, false, textCol, RectF(p - 40 * s, plot.GetBottom() + 2, 80 * s, catH), StringAlignmentCenter, StringAlignmentNear);
    } else {
      if (ch.majorGrid) g.DrawLine(&grid, plot.X, p, plot.GetRight(), p);
      Text(g, lab, fs, false, textCol, RectF(area.X, p - fs, plot.X - area.X - fs * 0.4f, fs * 2), StringAlignmentFar, StringAlignmentCenter);
    }
  }
  if (scatter) {
    for (double t = xmn; t <= xmx + xstep * 0.5; t += xstep) {
      float p = xPos(t);
      Text(g, Num(t, xstep), fs, false, textCol, RectF(p - 40 * s, plot.GetBottom() + 2, 80 * s, catH), StringAlignmentCenter, StringAlignmentNear);
    }
  }
  // category axis line at zero
  float zero = valPos(std::max(mn, std::min(mx, 0.0)));
  // category labels
  size_t nc = std::max<size_t>(1, n);
  float band = (bar ? plot.Height : plot.Width) / nc;
  if (!scatter) {
    float lw = 0;
    for (auto& c : cats) lw = std::max(lw, TextW(g, c, fs));
    size_t every = bar ? std::max<size_t>(1, (size_t)ceil(fs * 1.2f / band)) : std::max<size_t>(1, (size_t)ceil((lw + fs) / band));
    for (size_t i = 0; i < n; i += every) {
      if (bar) Text(g, cats[i], fs, false, textCol, RectF(area.X, plot.Y + band * i, plot.X - area.X - fs * 0.3f, band), StringAlignmentFar, StringAlignmentCenter);
      else Text(g, cats[i], fs, false, textCol, RectF(plot.X + band * i - band * (every - 1) / 2, plot.GetBottom() + 2, band * every, catH), StringAlignmentCenter, StringAlignmentNear);
    }
  }
  g.SetClip(RectF(plot.X - 1, plot.Y - 1, plot.Width + 2, plot.Height + 2));
  g.IntersectClip(outer);
  size_t ns = data.size();
  if (ch.type == CH_COLUMN || bar) {
    float gapF = 1.5f;  // gapWidth 150%
    float barW = stacked ? band / (1 + gapF) : band / (ns + gapF);
    float groupW = stacked ? barW : barW * ns;
    for (size_t i = 0; i < n; i++) {
      double pos = 0, neg = 0;
      for (size_t k = 0; k < ns; k++) {
        if (i >= data[k].v.size() || std::isnan(data[k].v[i])) continue;
        double v = data[k].v[i];
        if (percent) v = absSum[i] > 0 ? v / absSum[i] : 0;
        double a, b;
        if (stacked) { if (v >= 0) { a = pos; b = pos + v; pos = b; } else { a = neg; b = neg + v; neg = b; } }
        else { a = 0; b = v; }
        float p1 = valPos(std::max(mn, std::min(mx, a))), p2 = valPos(std::max(mn, std::min(mx, b)));
        float off = (band - groupW) / 2 + (stacked ? 0 : barW * k);
        SolidBrush br(C(data[k].color));
        if (bar) g.FillRectangle(&br, std::min(p1, p2), plot.Y + band * i + off, fabs(p2 - p1), barW);
        else g.FillRectangle(&br, plot.X + band * i + off, std::min(p1, p2), barW, fabs(p2 - p1));
      }
    }
  } else if (ch.type == CH_LINE || ch.type == CH_AREA) {
    std::vector<double> base(n, 0);
    for (size_t k = 0; k < ns; k++) {
      std::vector<PointF> pts;
      std::vector<PointF> lower;
      for (size_t i = 0; i < n; i++) {
        double v = i < data[k].v.size() ? data[k].v[i] : NAN;
        if (std::isnan(v)) { if (ch.type == CH_LINE && !stacked) { if (pts.size() > 1) { Pen pen(C(data[k].color), 2.25f * s); pen.SetLineJoin(LineJoinRound); g.DrawLines(&pen, pts.data(), (INT)pts.size()); } pts.clear(); continue; } v = 0; }
        if (percent) v = absSum[i] > 0 ? v / absSum[i] : 0;
        double top = stacked ? base[i] + v : v;
        float x = plot.X + band * i + band / 2;
        pts.push_back(PointF(x, valPos(std::max(mn, std::min(mx, top)))));
        lower.push_back(PointF(x, valPos(std::max(mn, std::min(mx, stacked ? base[i] : 0.0)))));
        if (stacked) base[i] = top;
      }
      if (ch.type == CH_AREA && pts.size() >= 2) {
        std::vector<PointF> poly = pts;
        for (size_t i = lower.size(); i-- > 0;) poly.push_back(lower[i]);
        SolidBrush br(C(data[k].color, stacked ? 255 : 200));
        g.FillPolygon(&br, poly.data(), (INT)poly.size());
      } else if (pts.size() >= 2) {
        Pen pen(C(data[k].color), 2.25f * s);
        pen.SetLineJoin(LineJoinRound);
        g.DrawLines(&pen, pts.data(), (INT)pts.size());
      } else if (pts.size() == 1) {
        SolidBrush br(C(data[k].color));
        g.FillEllipse(&br, pts[0].X - 3 * s, pts[0].Y - 3 * s, 6 * s, 6 * s);
      }
    }
  } else if (scatter) {
    for (size_t k = 0; k < ns; k++) {
      SolidBrush br(C(data[k].color));
      const SeriesData& d = data[k];
      for (size_t i = 0; i < d.v.size(); i++) {
        if (std::isnan(d.v[i])) continue;
        double xv = i < d.x.size() && !std::isnan(d.x[i]) ? d.x[i] : (double)(i + 1);
        float px = xPos(xv), py = valPos(d.v[i]);
        g.FillEllipse(&br, px - 3.5f * s, py - 3.5f * s, 7 * s, 7 * s);
      }
    }
  }
  g.SetClip(outer);
  // axis line
  if (bar) g.DrawLine(&axis, zero, plot.Y, zero, plot.GetBottom());
  else g.DrawLine(&axis, plot.X, zero, plot.GetRight(), zero);
}

}  // namespace qcsd
