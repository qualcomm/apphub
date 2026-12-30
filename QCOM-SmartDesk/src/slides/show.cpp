// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// Slide show: full-screen playback with slide transitions and entrance / exit animations, and
// the presenter view (current slide, next slide, notes, timer). Frames are composed with GDI
// (BitBlt / AlphaBlend) from pre-rendered slide bitmaps and per-shape premultiplied layers
// (rendered once on black and once on white to recover the alpha), so playback stays smooth.
#include "slides.h"
#include "../common/gfx.h"
#include <windowsx.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <memory>

namespace qcsd {
namespace sl {
namespace {

const wchar_t* kShowWnd = L"QCSDSlideShowWnd";
const wchar_t* kPresenterWnd = L"QCSDPresenterWnd";

struct Dib {
  HDC dc = nullptr;
  HBITMAP bmp = nullptr;
  HGDIOBJ old = nullptr;
  uint32_t* bits = nullptr;
  int w = 0, h = 0;
  Dib() = default;
  Dib(const Dib&) = delete;
  Dib& operator=(const Dib&) = delete;
  ~Dib() { Free(); }
  void Free() {
    if (dc) { SelectObject(dc, old); DeleteDC(dc); }
    if (bmp) DeleteObject(bmp);
    dc = nullptr; bmp = nullptr; bits = nullptr; w = h = 0;
  }
  bool Create(int ww, int hh) {
    if (dc && w == ww && h == hh) return true;
    Free();
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = std::max(1, ww);
    bi.bmiHeader.biHeight = -std::max(1, hh);
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* p = nullptr;
    bmp = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &p, nullptr, 0);
    if (!bmp) return false;
    bits = (uint32_t*)p;
    dc = CreateCompatibleDC(nullptr);
    old = SelectObject(dc, bmp);
    w = std::max(1, ww);
    h = std::max(1, hh);
    return true;
  }
  void Fill(COLORREF c) { RECT r = {0, 0, w, h}; HBRUSH b = CreateSolidBrush(c); FillRect(dc, &r, b); DeleteObject(b); }
  void Copy(const Dib& o) { BitBlt(dc, 0, 0, w, h, o.dc, 0, 0, SRCCOPY); }
};

struct Layer {
  Dib img;      // premultiplied BGRA, cropped to bbox
  RECT box = {};  // in frame coordinates
  bool empty = true;
};

struct Eff {
  Anim a;
  int shape = -1;   // top-level shape index
  int start = 0;    // ms from the start of the click group (delay included)
  int End() const { return start + (a.effect == AE_APPEAR ? 0 : std::max(1, a.dur)); }
};

double Ease(double p) { p = std::max(0.0, std::min(1.0, p)); return p < 0.5 ? 2 * p * p : 1 - pow(-2 * p + 2, 2) / 2; }

struct Show {
  Deck deck;
  std::vector<int> order;      // slide indices shown (hidden slides skipped)
  int pos = 0;                 // index into order; == order.size() => end screen
  int step = 0;                // click groups completed on the current slide
  std::vector<std::vector<Eff>> groups;
  bool autoFirst = false;
  std::vector<char> initVis;
  int W = 0, H = 0;            // frame size
  Dib frame, stat, from, to;
  std::map<int, std::unique_ptr<Layer>> layers;
  enum Phase { PH_IDLE, PH_TRANS, PH_ANIM, PH_END } phase = PH_IDLE;
  ULONGLONG t0 = 0, lastAction = 0;
  int transType = 0, transDir = 0, transDur = 0;
  int blank = 0;               // 0 none, 1 black, 2 white
  HWND audience = nullptr, presenter = nullptr, owner = nullptr;
  std::function<void(int)> onEnd;
  bool closing = false;
  bool preview = false;        // transition / animation preview of one slide: plays by itself, then closes
  // presenter view
  ULONGLONG timerStart = 0, pausedAt = 0;
  bool paused = false;
  int notesPt = 16;
  std::map<int, RECT> buttons;  // id -> rect
  Dib nextPrev;
  int nextPrevIdx = -2;

  int Cur() const { return pos < (int)order.size() ? order[pos] : -1; }
  const Slide* CurSlide() const { int c = Cur(); return c >= 0 ? &deck.slides[c] : nullptr; }

  int ShapeIndex(const Slide& s, int spid) {
    for (size_t i = 0; i < s.shapes.size(); i++) if (s.shapes[i].id == spid) return (int)i;
    return -1;
  }

  void Prepare() {
    groups.clear();
    layers.clear();
    autoFirst = false;
    initVis.clear();
    const Slide* s = CurSlide();
    if (!s) return;
    initVis.assign(s->shapes.size(), 1);
    std::vector<char> seen(s->shapes.size(), 0);
    int groupEnd = 0, prevStart = 0;
    for (size_t i = 0; i < s->anims.size(); i++) {
      const Anim& a = s->anims[i];
      int idx = ShapeIndex(*s, a.spid);
      if (idx < 0) continue;
      if (!seen[idx]) { seen[idx] = 1; if (!a.exit) initVis[idx] = 0; }
      bool newGroup = groups.empty() || a.trigger == AT_CLICK;
      if (groups.empty() && a.trigger != AT_CLICK) autoFirst = true;
      if (newGroup) { groups.emplace_back(); groupEnd = 0; prevStart = 0; }
      Eff e;
      e.a = a;
      e.shape = idx;
      int base = (a.trigger == AT_AFTER) ? groupEnd : (a.trigger == AT_WITH ? prevStart : 0);
      if (newGroup) base = 0;
      prevStart = base;
      e.start = base + a.delay;
      groups.back().push_back(e);
      groupEnd = std::max(groupEnd, e.End());
    }
  }

  std::vector<char> Vis(int stepsDone) {
    std::vector<char> v = initVis;
    for (int g = 0; g < stepsDone && g < (int)groups.size(); g++)
      for (auto& e : groups[g]) v[e.shape] = e.a.exit ? 0 : 1;
    return v;
  }

  void RenderStatic(Dib& d, const std::vector<char>& vis) {
    const Slide* s = CurSlide();
    d.Create(W, H);
    if (!s) { d.Fill(RGB(0, 0, 0)); return; }
    RenderOpts o;
    o.visible = &vis;
    RECT r = {0, 0, W, H};
    RenderSlideEx(d.dc, deck, *s, r, o);
  }

  Layer* GetLayer(int idx) {
    auto it = layers.find(idx);
    if (it != layers.end()) return it->second.get();
    auto L = std::make_unique<Layer>();
    const Slide* s = CurSlide();
    Dib black, white;
    black.Create(W, H);
    white.Create(W, H);
    black.Fill(RGB(0, 0, 0));
    white.Fill(RGB(255, 255, 255));
    RenderOpts o;
    o.only = idx;
    RECT r = {0, 0, W, H};
    RenderSlideEx(black.dc, deck, *s, r, o);
    RenderSlideEx(white.dc, deck, *s, r, o);
    GdiFlush();
    int l = W, t = H, rr = -1, b = -1;
    for (int y = 0; y < H; y++)
      for (int x = 0; x < W; x++) {
        uint32_t pb = black.bits[y * W + x], pw = white.bits[y * W + x];
        if (pb != pw || pb != 0) {  // anything drawn
          if ((pb & 0xFFFFFF) == 0 && (pw & 0xFFFFFF) == 0xFFFFFF) continue;
          l = std::min(l, x); rr = std::max(rr, x); t = std::min(t, y); b = std::max(b, y);
        }
      }
    if (rr >= l && b >= t) {
      L->box = {l, t, rr + 1, b + 1};
      int lw = rr - l + 1, lh = b - t + 1;
      L->img.Create(lw, lh);
      for (int y = 0; y < lh; y++)
        for (int x = 0; x < lw; x++) {
          uint32_t pb = black.bits[(y + t) * W + x + l], pw = white.bits[(y + t) * W + x + l];
          std::array<int, 3> a{}, c{};
          for (int k = 0; k < 3; k++) {
            int vb = (pb >> (8 * k)) & 255, vw = (pw >> (8 * k)) & 255;
            a[k] = 255 - std::max(0, vw - vb);
            c[k] = vb;
          }
          int al = (a[0] + a[1] + a[2]) / 3;
          for (int k = 0; k < 3; k++) c[k] = std::min(c[k], al);
          L->img.bits[y * lw + x] = ((uint32_t)al << 24) | ((uint32_t)c[2] << 16) | ((uint32_t)c[1] << 8) | (uint32_t)c[0];
        }
      L->empty = false;
    }
    layers[idx] = std::move(L);
    return layers[idx].get();
  }

  static void Blend(HDC dst, int x, int y, int w, int h, const Layer& L, int sx, int sy, int sw, int sh, int alpha) {
    if (w <= 0 || h <= 0 || sw <= 0 || sh <= 0 || alpha <= 0) return;
    BLENDFUNCTION bf = {AC_SRC_OVER, 0, (BYTE)std::min(255, alpha), AC_SRC_ALPHA};
    AlphaBlend(dst, x, y, w, h, L.img.dc, sx, sy, sw, sh, bf);
  }

  // Draws a shape layer at the state 'q' (0 hidden .. 1 fully shown) of an effect.
  void DrawEffect(HDC dc, const Eff& e, double q) {
    Layer* L = GetLayer(e.shape);
    if (!L || L->empty) return;
    const RECT& b = L->box;
    int bw = b.right - b.left, bh = b.bottom - b.top;
    q = std::max(0.0, std::min(1.0, q));
    switch (e.a.effect) {
      case AE_APPEAR: if (q > 0) Blend(dc, b.left, b.top, bw, bh, *L, 0, 0, bw, bh, 255); break;
      case AE_FADE: Blend(dc, b.left, b.top, bw, bh, *L, 0, 0, bw, bh, (int)(255 * q)); break;
      case AE_FLY: {
        double k = 1 - Ease(q);
        int dx = 0, dy = 0;
        if (e.a.dir == 1) dy = -(int)(b.bottom * k);
        else if (e.a.dir == 2) dx = (int)((W - b.left) * k);
        else if (e.a.dir == 8) dx = -(int)(b.right * k);
        else dy = (int)((H - b.top) * k);
        Blend(dc, b.left + dx, b.top + dy, bw, bh, *L, 0, 0, bw, bh, 255);
        break;
      }
      case AE_WIPE: {
        int vw = (int)(bw * q + 0.5), vh = (int)(bh * q + 0.5);
        if (e.a.dir == 1) Blend(dc, b.left, b.top, bw, vh, *L, 0, 0, bw, vh, 255);
        else if (e.a.dir == 8) Blend(dc, b.left, b.top, vw, bh, *L, 0, 0, vw, bh, 255);
        else if (e.a.dir == 2) Blend(dc, b.right - vw, b.top, vw, bh, *L, bw - vw, 0, vw, bh, 255);
        else Blend(dc, b.left, b.bottom - vh, bw, vh, *L, 0, bh - vh, bw, vh, 255);
        break;
      }
      case AE_ZOOM: {
        double s = Ease(q);
        int w = (int)(bw * s), h = (int)(bh * s);
        int cx = (b.left + b.right) / 2, cy = (b.top + b.bottom) / 2;
        Blend(dc, cx - w / 2, cy - h / 2, w, h, *L, 0, 0, bw, bh, (int)(255 * q));
        break;
      }
    }
  }

  // ---- frame composition
  void ComposeAnim(ULONGLONG now) {
    frame.Copy(stat);
    if (step >= (int)groups.size()) return;
    auto& g = groups[step];
    int t = (int)(now - t0);
    std::vector<char> before = Vis(step);
    std::vector<int> shapes;  // in first-effect order
    for (auto& e : g) if (std::find(shapes.begin(), shapes.end(), e.shape) == shapes.end()) shapes.push_back(e.shape);
    for (int sidx : shapes) {
      const Eff* cur = nullptr;
      const Eff* first = nullptr;
      for (auto& e : g) {
        if (e.shape != sidx) continue;
        if (!first) first = &e;
        if (t >= e.start) cur = &e;
      }
      if (cur) {
        double p = cur->a.effect == AE_APPEAR ? 1.0 : (t - cur->start) / (double)std::max(1, cur->a.dur);
        p = std::min(1.0, p);
        DrawEffect(frame.dc, *cur, cur->a.exit ? 1 - p : p);
      } else if (first && before[sidx]) {
        DrawEffect(frame.dc, *first, 1.0);  // not started yet: still as before the group
      }
    }
  }

  int GroupLength(int g) {
    int m = 0;
    if (g >= 0 && g < (int)groups.size()) for (auto& e : groups[g]) m = std::max(m, e.End());
    return m;
  }

  void ComposeTrans(double p) {
    int w = W, h = H;
    double e = (transType == TR_FADE || transType == TR_WIPE || transType == TR_SPLIT) ? p : Ease(p);
    HDC dc = frame.dc;
    auto blt = [&](Dib& src, int x, int y) { BitBlt(dc, x, y, w, h, src.dc, 0, 0, SRCCOPY); };
    auto part = [&](Dib& src, int x, int y, int cw, int ch) { if (cw > 0 && ch > 0) BitBlt(dc, x, y, cw, ch, src.dc, x, y, SRCCOPY); };
    int dx = 0, dy = 0;
    int d = transDir & 3;
    if (d == 0) dx = -1; else if (d == 1) dy = -1; else if (d == 2) dx = 1; else dy = 1;
    switch (transType) {
      case TR_FADE: {
        blt(from, 0, 0);
        BLENDFUNCTION bf = {AC_SRC_OVER, 0, (BYTE)(255 * e), 0};
        AlphaBlend(dc, 0, 0, w, h, to.dc, 0, 0, w, h, bf);
        break;
      }
      case TR_PUSH:
        blt(from, (int)(dx * e * w), (int)(dy * e * h));
        blt(to, (int)(dx * (e - 1) * w), (int)(dy * (e - 1) * h));
        break;
      case TR_COVER:
        blt(from, 0, 0);
        blt(to, (int)(dx * (e - 1) * w), (int)(dy * (e - 1) * h));
        break;
      case TR_UNCOVER:
        blt(to, 0, 0);
        blt(from, (int)(dx * e * w), (int)(dy * e * h));
        break;
      case TR_WIPE: {
        blt(from, 0, 0);
        int vw = (int)(w * e), vh = (int)(h * e);
        if (d == 0) part(to, w - vw, 0, vw, h);
        else if (d == 1) part(to, 0, h - vh, w, vh);
        else if (d == 2) part(to, 0, 0, vw, h);
        else part(to, 0, 0, w, vh);
        break;
      }
      case TR_SPLIT: {
        blt(from, 0, 0);
        bool vert = (transDir & 3) < 2, in = (transDir & 1) != 0;
        int n = (int)((vert ? w : h) * e);
        if (vert) {
          if (!in) part(to, (w - n) / 2, 0, n, h);
          else { part(to, 0, 0, n / 2, h); part(to, w - n / 2, 0, n / 2, h); }
        } else {
          if (!in) part(to, 0, (h - n) / 2, w, n);
          else { part(to, 0, 0, w, n / 2); part(to, 0, h - n / 2, w, n / 2); }
        }
        break;
      }
      case TR_ZOOM: {
        if (transDir == 1) {  // out: the old slide shrinks away
          blt(to, 0, 0);
          double s = 1 - 0.7 * e;
          int zw = (int)(w * s), zh = (int)(h * s);
          BLENDFUNCTION bf = {AC_SRC_OVER, 0, (BYTE)(255 * (1 - e)), 0};
          SetStretchBltMode(dc, HALFTONE);
          AlphaBlend(dc, (w - zw) / 2, (h - zh) / 2, zw, zh, from.dc, 0, 0, w, h, bf);
        } else {
          blt(from, 0, 0);
          double s = 0.3 + 0.7 * e;
          int zw = (int)(w * s), zh = (int)(h * s);
          BLENDFUNCTION bf = {AC_SRC_OVER, 0, (BYTE)(255 * std::min(1.0, e * 1.5)), 0};
          AlphaBlend(dc, (w - zw) / 2, (h - zh) / 2, zw, zh, to.dc, 0, 0, w, h, bf);
        }
        break;
      }
      default: blt(to, 0, 0); break;
    }
  }

  void Invalidate() {
    if (audience) InvalidateRect(audience, nullptr, FALSE);
    if (presenter) InvalidateRect(presenter, nullptr, FALSE);
  }

  // ---- state machine
  void EnterSlide(bool withTransition) {
    Prepare();
    step = 0;
    const Slide* s = CurSlide();
    if (!s) { phase = PH_END; frame.Create(W, H); frame.Fill(RGB(0, 0, 0)); Invalidate(); return; }
    RenderStatic(to, Vis(0));
    int tt = s->trans.type;
    if (withTransition && tt != TR_NONE && tt != TR_CUT) {
      from.Create(W, H);
      from.Copy(frame);
      transType = tt;
      transDir = s->trans.dir;
      transDur = s->trans.dur > 0 ? s->trans.dur : DefaultTransitionMs(tt);
      phase = PH_TRANS;
      t0 = GetTickCount64();
      ComposeTrans(0);
    } else {
      frame.Copy(to);
      phase = PH_IDLE;
      AfterTransition();
    }
    lastAction = GetTickCount64();
    Invalidate();
  }

  void AfterTransition() {
    phase = PH_IDLE;
    lastAction = GetTickCount64();
    frame.Copy(to);
    if (autoFirst && step == 0 && !groups.empty()) PlayGroup();
  }

  void PlayGroup() {
    if (step >= (int)groups.size()) return;
    std::vector<char> vis = Vis(step);
    for (auto& e : groups[step]) vis[e.shape] = 0;
    RenderStatic(stat, vis);
    for (auto& e : groups[step]) GetLayer(e.shape);  // render the layers before the clock starts
    phase = PH_ANIM;
    t0 = GetTickCount64();
    ComposeAnim(t0);
    Invalidate();
  }

  void FinishGroup() {
    step++;
    RenderStatic(stat, Vis(step));
    frame.Copy(stat);
    phase = PH_IDLE;
    lastAction = GetTickCount64();
    // an 'after previous' / 'with previous' head of the next group never exists (they join groups)
    Invalidate();
  }

  void Next() {
    if (blank) { blank = 0; Invalidate(); return; }
    switch (phase) {
      case PH_TRANS: AfterTransition(); Invalidate(); return;
      case PH_ANIM: FinishGroup(); return;
      case PH_END: Close(); return;
      default: break;
    }
    if (step < (int)groups.size()) { PlayGroup(); lastAction = GetTickCount64(); return; }
    pos++;
    EnterSlide(true);
  }

  void Prev() {
    if (blank) { blank = 0; Invalidate(); return; }
    if (phase == PH_TRANS || phase == PH_ANIM) { phase = PH_IDLE; }
    if (phase == PH_END) { pos = (int)order.size() - 1; Prepare(); step = (int)groups.size(); RenderStatic(stat, Vis(step)); frame.Copy(stat); phase = PH_IDLE; Invalidate(); return; }
    if (step > 0) { step--; RenderStatic(stat, Vis(step)); frame.Copy(stat); Invalidate(); return; }
    if (pos == 0) { RenderStatic(stat, Vis(0)); frame.Copy(stat); Invalidate(); return; }
    pos--;
    Prepare();
    step = (int)groups.size();
    RenderStatic(stat, Vis(step));
    frame.Copy(stat);
    phase = PH_IDLE;
    lastAction = GetTickCount64();
    Invalidate();
  }

  void GoTo(int p) {
    pos = std::max(0, std::min((int)order.size() - 1, p));
    EnterSlide(false);
  }

  void Tick() {
    if (closing) return;
    ULONGLONG now = GetTickCount64();
    if (phase == PH_TRANS) {
      double p = (now - t0) / (double)std::max(1, transDur);
      if (p >= 1) AfterTransition();
      else ComposeTrans(p);
      Invalidate();
    } else if (phase == PH_ANIM) {
      if ((int)(now - t0) >= GroupLength(step)) FinishGroup();
      else { ComposeAnim(now); Invalidate(); }
    } else if (phase == PH_IDLE) {
      const Slide* s = CurSlide();
      if (preview) {
        if (step < (int)groups.size()) { if (now - lastAction > 300) PlayGroup(); }
        else if (now - lastAction > 1000) { Close(); return; }
      } else if (s && s->trans.advAfter >= 0 && !blank && (int)(now - lastAction) >= s->trans.advAfter) { Next(); return; }
    }
    static ULONGLONG lastSec = 0;
    if (presenter && now / 500 != lastSec) { lastSec = now / 500; if (phase == PH_IDLE || phase == PH_END) InvalidateRect(presenter, nullptr, FALSE); }
  }

  // Closing is deferred to a posted message so no member runs after the object is deleted.
  void Close() {
    if (closing) return;
    closing = true;
    HWND h = audience ? audience : presenter;
    if (h) PostMessageW(h, WM_APP + 7, 0, 0);
    else DoClose();
  }
  void DoClose() {
    int last = Cur() >= 0 ? Cur() : (order.empty() ? 0 : order.back());
    HWND a = audience, p = presenter;
    audience = presenter = nullptr;
    if (a) { KillTimer(a, 1); DestroyWindow(a); }
    if (p) { KillTimer(p, 1); DestroyWindow(p); }
    auto cb = onEnd;
    delete this;
    if (cb) cb(last);
  }

  // ---- painting
  void DrawFrame(HDC dc, const RECT& area, bool letterbox) {
    int aw = area.right - area.left, ah = area.bottom - area.top;
    double ar = (double)W / H;
    int w = aw, h = (int)(aw / ar);
    if (h > ah) { h = ah; w = (int)(ah * ar); }
    int x = area.left + (aw - w) / 2, y = area.top + (ah - h) / 2;
    if (letterbox) { HBRUSH b = (HBRUSH)GetStockObject(BLACK_BRUSH); FillRect(dc, &area, b); }
    RECT fr = {x, y, x + w, y + h};
    if (blank) { HBRUSH b = CreateSolidBrush(blank == 1 ? RGB(0, 0, 0) : RGB(255, 255, 255)); FillRect(dc, &fr, b); DeleteObject(b); return; }
    if (phase == PH_END) {
      FillRect(dc, &fr, (HBRUSH)GetStockObject(BLACK_BRUSH));
      HFONT f = UiFont(96, std::max(9, h / 40));
      HGDIOBJ of = SelectObject(dc, f);
      SetTextColor(dc, RGB(220, 220, 220));
      SetBkMode(dc, TRANSPARENT);
      RECT t = {fr.left, fr.top + h / 20, fr.right, fr.top + h / 5};
      DrawTextW(dc, tr(L"End of slide show, click to exit.", L"放映结束，单击鼠标退出。"), -1, &t, DT_CENTER | DT_SINGLELINE);
      SelectObject(dc, of);
      DeleteObject(f);
      return;
    }
    if (w == W && h == H) BitBlt(dc, x, y, w, h, frame.dc, 0, 0, SRCCOPY);
    else { SetStretchBltMode(dc, HALFTONE); SetBrushOrgEx(dc, 0, 0, nullptr); StretchBlt(dc, x, y, w, h, frame.dc, 0, 0, W, H, SRCCOPY); }
  }

  void PaintAudience(HDC dc, const RECT& rc) { DrawFrame(dc, rc, true); }

  std::wstring Elapsed() {
    ULONGLONG ms = (paused ? pausedAt : GetTickCount64()) - timerStart;
    int s = (int)(ms / 1000);
    return Fmt(L"%02d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
  }

  void Button(HDC dc, int id, const RECT& r, const wchar_t* text, HFONT f) {
    buttons[id] = r;
    HBRUSH b = CreateSolidBrush(RGB(58, 58, 62));
    FillRect(dc, &r, b);
    DeleteObject(b);
    HGDIOBJ of = SelectObject(dc, f);
    SetTextColor(dc, RGB(235, 235, 235));
    RECT t = r;
    DrawTextW(dc, text, -1, &t, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, of);
  }

  void PaintPresenter(HDC dc, const RECT& rc) {
    HWND hw = presenter;
    int dpi = 96;
    if (hw) dpi = std::max(96, Dpi(hw));
    auto S = [&](int v) { return MulDiv(v, dpi, 96); };
    HBRUSH bg = CreateSolidBrush(RGB(30, 30, 32));
    FillRect(dc, &rc, bg);
    DeleteObject(bg);
    SetBkMode(dc, TRANSPARENT);
    buttons.clear();
    HFONT big = UiFont(dpi, 20, true), mid = UiFont(dpi, 11), smallF = UiFont(dpi, 10);
    int m = S(16), top = S(56), bottomH = S(56);
    // top bar: timer + clock
    HGDIOBJ of = SelectObject(dc, big);
    SetTextColor(dc, RGB(255, 255, 255));
    RECT tr0 = {m, S(8), m + S(200), top - S(8)};
    DrawTextW(dc, Elapsed().c_str(), -1, &tr0, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    SYSTEMTIME st;
    GetLocalTime(&st);
    RECT tc = {rc.right - m - S(200), S(8), rc.right - m, top - S(8)};
    DrawTextW(dc, Fmt(L"%02d:%02d", st.wHour, st.wMinute).c_str(), -1, &tc, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, of);
    Button(dc, 10, {m + S(210), S(14), m + S(300), top - S(14)}, paused ? tr(L"Resume", L"继续") : tr(L"Pause", L"暂停"), smallF);
    Button(dc, 11, {m + S(308), S(14), m + S(398), top - S(14)}, tr(L"Reset", L"重置"), smallF);
    // current slide (left 60 %)
    int split = rc.left + (rc.right - rc.left) * 3 / 5;
    RECT cur = {m, top, split - m, rc.bottom - bottomH - m};
    DrawFrame(dc, cur, false);
    buttons[1] = cur;
    // next slide
    of = SelectObject(dc, mid);
    SetTextColor(dc, RGB(200, 200, 200));
    RECT nl = {split, top, rc.right - m, top + S(24)};
    DrawTextW(dc, tr(L"Next slide", L"下一张"), -1, &nl, DT_LEFT | DT_SINGLELINE);
    int nextIdx = pos + 1 < (int)order.size() ? order[pos + 1] : -1;
    int nw = rc.right - m - split, nh = (int)(nw * (double)deck.cy / deck.cx);
    nh = std::min<int>(nh, (rc.bottom - top) / 2);
    nw = (int)(nh * (double)deck.cx / deck.cy);
    RECT nr = {split, top + S(28), split + nw, top + S(28) + nh};
    if (nextIdx >= 0) {
      if (nextPrevIdx != nextIdx || nextPrev.w != nw || nextPrev.h != nh) {
        nextPrev.Create(nw, nh);
        RECT r = {0, 0, nw, nh};
        RenderSlide(nextPrev.dc, deck, deck.slides[nextIdx], r, false);
        nextPrevIdx = nextIdx;
      }
      BitBlt(dc, nr.left, nr.top, nw, nh, nextPrev.dc, 0, 0, SRCCOPY);
    } else {
      HBRUSH b = CreateSolidBrush(RGB(0, 0, 0));
      FillRect(dc, &nr, b);
      DeleteObject(b);
      RECT t = nr;
      DrawTextW(dc, tr(L"End of slide show", L"放映结束"), -1, &t, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    // notes
    RECT nh2 = {split, nr.bottom + S(12), rc.right - m, nr.bottom + S(36)};
    DrawTextW(dc, tr(L"Notes", L"备注"), -1, &nh2, DT_LEFT | DT_SINGLELINE);
    Button(dc, 12, {rc.right - m - S(80), nh2.top, rc.right - m - S(44), nh2.bottom}, L"A+", smallF);
    Button(dc, 13, {rc.right - m - S(38), nh2.top, rc.right - m, nh2.bottom}, L"A-", smallF);
    SelectObject(dc, of);
    const Slide* s = CurSlide();
    HFONT nf = UiFont(dpi, notesPt);
    of = SelectObject(dc, nf);
    SetTextColor(dc, RGB(240, 240, 240));
    RECT nt = {split, nh2.bottom + S(6), rc.right - m, rc.bottom - bottomH - m};
    std::wstring notes = s ? s->notes : L"";
    if (Trim(notes).empty()) { SetTextColor(dc, RGB(130, 130, 130)); notes = tr(L"No notes", L"无备注"); }
    DrawTextW(dc, notes.c_str(), -1, &nt, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL);
    SelectObject(dc, of);
    DeleteObject(nf);
    // bottom bar
    int by = rc.bottom - bottomH;
    int bw = S(120), gap = S(8);
    int x = m;
    Button(dc, 20, {x, by + S(8), x + bw, rc.bottom - S(8)}, tr(L"\u25C0 Previous", L"\u25C0 上一步"), mid); x += bw + gap;
    Button(dc, 21, {x, by + S(8), x + bw, rc.bottom - S(8)}, tr(L"Next \u25B6", L"下一步 \u25B6"), mid); x += bw + gap;
    Button(dc, 22, {x, by + S(8), x + bw, rc.bottom - S(8)}, tr(L"Black Screen", L"黑屏"), mid); x += bw + gap;
    Button(dc, 23, {x, by + S(8), x + bw, rc.bottom - S(8)}, tr(L"End Show", L"结束放映"), mid);
    of = SelectObject(dc, mid);
    SetTextColor(dc, RGB(220, 220, 220));
    RECT sn = {split, by, rc.right - m, rc.bottom};
    DrawTextW(dc, Fmt(tr(L"Slide %d of %d", L"幻灯片 %d / %d"), std::min(pos + 1, (int)order.size()), (int)order.size()).c_str(), -1, &sn, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, of);
    DeleteObject(big);
    DeleteObject(mid);
    DeleteObject(smallF);
  }

  void PresenterClick(POINT p) {
    for (auto& b : buttons) {
      if (!PtInRect(&b.second, p)) continue;
      switch (b.first) {
        case 1: Next(); return;
        case 10:
          if (paused) { timerStart += GetTickCount64() - pausedAt; paused = false; }
          else { pausedAt = GetTickCount64(); paused = true; }
          InvalidateRect(presenter, nullptr, FALSE);
          return;
        case 11: timerStart = GetTickCount64(); pausedAt = timerStart; InvalidateRect(presenter, nullptr, FALSE); return;
        case 12: notesPt = std::min(48, notesPt + 2); InvalidateRect(presenter, nullptr, FALSE); return;
        case 13: notesPt = std::max(8, notesPt - 2); InvalidateRect(presenter, nullptr, FALSE); return;
        case 20: Prev(); return;
        case 21: Next(); return;
        case 22: blank = blank == 1 ? 0 : 1; Invalidate(); return;
        case 23: Close(); return;
      }
    }
  }

  bool Key(WPARAM vk) {
    switch (vk) {
      case VK_ESCAPE: case VK_SUBTRACT: case VK_OEM_MINUS: Close(); return true;
      case VK_RIGHT: case VK_DOWN: case VK_SPACE: case VK_RETURN: case VK_NEXT: case 'N': Next(); return true;
      case VK_LEFT: case VK_UP: case VK_BACK: case VK_PRIOR: case 'P': Prev(); return true;
      case VK_HOME: GoTo(0); return true;
      case VK_END: GoTo((int)order.size() - 1); return true;
      case 'B': case VK_OEM_PERIOD: blank = blank == 1 ? 0 : 1; Invalidate(); return true;
      case 'W': case VK_OEM_COMMA: blank = blank == 2 ? 0 : 2; Invalidate(); return true;
    }
    return false;
  }

  static void Paint(HWND h, Show* s, bool pres) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT rc;
    GetClientRect(h, &rc);
    Dib back;
    back.Create(rc.right, rc.bottom);
    if (pres) s->PaintPresenter(back.dc, rc); else s->PaintAudience(back.dc, rc);
    BitBlt(dc, 0, 0, rc.right, rc.bottom, back.dc, 0, 0, SRCCOPY);
    EndPaint(h, &ps);
  }

  static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    Show* s = (Show*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (m == WM_NCCREATE) { s = (Show*)((CREATESTRUCTW*)lp)->lpCreateParams; SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)s); }
    if (!s) return DefWindowProcW(h, m, wp, lp);
    bool pres = h == s->presenter;
    switch (m) {
      case WM_PAINT: Paint(h, s, pres); return 0;
      case WM_ERASEBKGND: return 1;
      case WM_TIMER: s->Tick(); return 0;
      case WM_KEYDOWN: case WM_SYSKEYDOWN: if (s->Key(wp)) return 0; break;
      case WM_CHAR: return 0;
      case WM_LBUTTONDOWN: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (pres) s->PresenterClick(p);
        else { const Slide* sl = s->CurSlide(); if (!sl || sl->trans.advClick || s->phase != PH_IDLE || s->step < (int)s->groups.size()) s->Next(); }
        return 0;
      }
      case WM_RBUTTONDOWN: s->Prev(); return 0;
      case WM_MOUSEWHEEL: if (GET_WHEEL_DELTA_WPARAM(wp) > 0) s->Prev(); else s->Next(); return 0;
      case WM_CLOSE: s->Close(); return 0;
      case WM_APP + 7: s->DoClose(); return 0;
      case WM_DESTROY:
        SetWindowLongPtrW(h, GWLP_USERDATA, 0);
        if (pres) s->presenter = nullptr; else s->audience = nullptr;
        if (!s->closing) { s->closing = false; s->Close(); }
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
  }
};

struct MonCollect { std::vector<MONITORINFOEXW> v; };
BOOL CALLBACK MonEnum(HMONITOR m, HDC, LPRECT, LPARAM lp) {
  MONITORINFOEXW mi;
  mi.cbSize = sizeof(mi);
  if (GetMonitorInfoW(m, &mi)) ((MonCollect*)lp)->v.push_back(mi);
  return TRUE;
}

void Register() {
  static bool done = false;
  if (done) return;
  WNDCLASSEXW wc = {sizeof(wc)};
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
  wc.lpfnWndProc = Show::Proc;
  wc.lpszClassName = kShowWnd;
  RegisterClassExW(&wc);
  wc.lpszClassName = kPresenterWnd;
  RegisterClassExW(&wc);
  done = true;
}

}  // namespace

HWND StartSlideShow(HWND owner, const Deck& deck, int from, int presenterMode, std::function<void(int)> onEnd) {
  Register();
  GdiplusStartupOnce();
  Show* s = new Show();
  s->deck = deck;
  s->owner = owner;
  s->onEnd = std::move(onEnd);
  for (int i = 0; i < (int)deck.slides.size(); i++) if (!deck.slides[i].hidden || i == from) s->order.push_back(i);
  if (s->order.empty()) for (int i = 0; i < (int)deck.slides.size(); i++) s->order.push_back(i);
  s->pos = 0;
  for (int i = 0; i < (int)s->order.size(); i++) if (s->order[i] == from) s->pos = i;
  // monitors: the presenter view stays on the owner's monitor, the show goes to another one
  MonCollect mc;
  EnumDisplayMonitors(nullptr, nullptr, MonEnum, (LPARAM)&mc);
  HMONITOR om = MonitorFromWindow(owner, MONITOR_DEFAULTTOPRIMARY);
  MONITORINFO omi = {sizeof(omi)};
  GetMonitorInfoW(om, &omi);
  RECT audRc = omi.rcMonitor, presRc = omi.rcMonitor;
  bool two = false;
  for (auto& mi : mc.v)
    if (!EqualRect(&mi.rcMonitor, &omi.rcMonitor)) { audRc = mi.rcMonitor; two = true; break; }
  s->preview = presenterMode == 3;
  if (s->preview) { s->order.clear(); s->order.push_back(std::max(0, std::min(from, (int)deck.slides.size() - 1))); s->pos = 0; }
  bool wantPresenter = presenterMode == 2 || (presenterMode == 1 && two);
  bool wantAudience = !(wantPresenter && !two);
  if (!wantPresenter) audRc = omi.rcMonitor;
  // frame size = size of the slide on the audience screen
  RECT fr = wantAudience ? audRc : presRc;
  int aw = fr.right - fr.left, ah = fr.bottom - fr.top;
  if (!wantAudience) { aw = aw * 3 / 5; ah = ah * 4 / 5; }
  double ar = (double)deck.cx / deck.cy;
  int w = aw, h = (int)(aw / ar);
  if (h > ah) { h = ah; w = (int)(ah * ar); }
  s->W = std::max(16, w);
  s->H = std::max(9, h);
  s->frame.Create(s->W, s->H);
  s->timerStart = GetTickCount64();
  HINSTANCE hi = GetModuleHandleW(nullptr);
  if (wantAudience)
    s->audience = CreateWindowExW(WS_EX_TOPMOST, kShowWnd, L"QCOM-SmartDesk Slide Show", WS_POPUP, audRc.left, audRc.top, audRc.right - audRc.left, audRc.bottom - audRc.top, nullptr, nullptr, hi, s);
  if (wantPresenter)
    s->presenter = CreateWindowExW(wantAudience ? 0 : WS_EX_TOPMOST, kPresenterWnd, L"QCOM-SmartDesk Presenter View", WS_POPUP, presRc.left, presRc.top, presRc.right - presRc.left, presRc.bottom - presRc.top, nullptr, nullptr, hi, s);
  HWND main = s->audience ? s->audience : s->presenter;
  if (!main) { delete s; return nullptr; }
  if (s->preview) { s->frame.Fill(RGB(0, 0, 0)); s->EnterSlide(true); }
  else s->EnterSlide(false);
  if (s->audience) { ShowWindow(s->audience, SW_SHOW); SetTimer(s->audience, 1, 10, nullptr); }
  if (s->presenter) { ShowWindow(s->presenter, SW_SHOW); if (!s->audience) SetTimer(s->presenter, 1, 10, nullptr); }
  HWND focus = s->presenter ? s->presenter : s->audience;
  SetForegroundWindow(focus);
  SetFocus(focus);
  return main;
}

}  // namespace sl
}  // namespace qcsd
