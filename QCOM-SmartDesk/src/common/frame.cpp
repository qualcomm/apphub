// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
#include "frame.h"
#include "theme.h"
#include "services.h"
#include <commctrl.h>
#include <shellapi.h>
#include <windowsx.h>
#include <algorithm>
#include <map>

namespace qcsd {

namespace {

std::vector<Frame*> g_frames;   // open (non-headless) document windows in tab order
HWND g_lastActive = nullptr;
bool g_shutdown = false;
int g_tabsOn = -1;

const wchar_t* kTabsClass = L"QCSDDocTabs";

int KindIndex(DocKind k) {
  switch (k) {
    case DocKind::Writer: return 1;
    case DocKind::Sheet: return 2;
    case DocKind::Slides: return 3;
    case DocKind::Pdf: return 4;
    default: return 0;
  }
}

Frame* FindFrame(HWND h) {
  for (Frame* f : g_frames)
    if (f->hwnd() == h) return f;
  return nullptr;
}

void InvalidateAllStrips() {
  for (Frame* f : g_frames)
    if (f->tabStrip()) InvalidateRect(f->tabStrip(), nullptr, FALSE);
}

void RelayoutAll() {
  for (Frame* f : g_frames) {
    RECT rc;
    GetClientRect(f->hwnd(), &rc);
    SendMessageW(f->hwnd(), WM_SIZE, SIZE_RESTORED, MAKELPARAM(rc.right, rc.bottom));
  }
}

void SyncShellChecks() {
  int lang = GetLanguageSetting();
  ThemeMode tm = GetThemeMode();
  for (Frame* f : g_frames) {
    for (int i = 0; i < 3; i++) f->rb.SetChecked(CMD_LANG_SYSTEM + i, lang == i);
    for (int i = 0; i < 3; i++) f->rb.SetChecked(CMD_THEME_SYSTEM + i, (int)tm == i);
    f->rb.SetChecked(CMD_TABS_TOGGLE, TabsEnabled());
  }
}

UINT RestartMsg() {
  static UINT m = RegisterWindowMessageW(L"QCOM-SmartDesk.Restart");
  return m;
}

HICON KindIcon(int kind, int size) {
  static std::map<int, HICON> cache;
  int key = kind * 10000 + size;
  auto it = cache.find(key);
  if (it != cache.end()) return it->second;
  HICON h = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(101 + kind), IMAGE_ICON, size, size, 0);
  cache[key] = h;
  return h;
}

HWND VisibleDoc(HWND except) {
  if (g_lastActive && g_lastActive != except && IsWindowVisible(g_lastActive) && FindFrame(g_lastActive)) return g_lastActive;
  for (Frame* f : g_frames)
    if (f->hwnd() != except && IsWindowVisible(f->hwnd())) return f->hwnd();
  return nullptr;
}

void MovePlacement(HWND from, HWND to) {
  WINDOWPLACEMENT wp = {sizeof(wp)};
  GetWindowPlacement(from, &wp);
  if (IsZoomed(from)) wp.showCmd = SW_SHOWMAXIMIZED;
  else if (IsIconic(from)) wp.showCmd = (wp.flags & WPF_RESTORETOMAXIMIZED) ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
  else wp.showCmd = SW_SHOWNORMAL;
  SetWindowPlacement(to, &wp);
  ShowWindow(to, wp.showCmd);
}

// ------------------------------------------------------------------ document tab strip

struct TabStrip {
  Frame* owner;
  int hot = -1, hotPart = 0;  // part: 0 tab, 1 close, 2 plus
  int pressed = -1, pressedPart = 0;
  bool tracking = false;
  HWND tip = nullptr;
  int tools = 0;
  std::vector<RECT> rects;
  RECT plus = {};
};

int S(HWND h, int v) { return MulDiv(v, Dpi(h), 96); }

void StripLayout(HWND h, TabStrip* ts) {
  RECT cr;
  GetClientRect(h, &cr);
  int n = (int)g_frames.size();
  int plusW = S(h, 34);
  int x = S(h, 6);
  int avail = cr.right - x - plusW - S(h, 12);
  int w = n ? std::clamp(avail / std::max(1, n), S(h, 80), S(h, 230)) : 0;
  ts->rects.assign(n, RECT{});
  for (int i = 0; i < n; i++) {
    ts->rects[i] = {x, S(h, 5), x + w, cr.bottom};
    x += w;
  }
  ts->plus = {x + S(h, 4), S(h, 6), x + S(h, 4) + plusW - S(h, 6), cr.bottom - S(h, 4)};
  // tooltips: one per tab
  if (ts->tip) {
    for (int i = 0; i < std::max(n, ts->tools); i++) {
      TOOLINFOW ti = {sizeof(ti)};
      ti.hwnd = h;
      ti.uId = i + 1;
      if (i >= n) { SendMessageW(ts->tip, TTM_DELTOOLW, 0, (LPARAM)&ti); continue; }
      const bool isNew = i >= ts->tools;
      ti.rect = ts->rects.at(i);
      if (isNew) {
        ti.uFlags = TTF_SUBCLASS;
        ti.lpszText = LPSTR_TEXTCALLBACKW;
        SendMessageW(ts->tip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
      } else SendMessageW(ts->tip, TTM_NEWTOOLRECTW, 0, (LPARAM)&ti);
    }
    ts->tools = n;
  }
}

RECT CloseRect(HWND h, const RECT& tab) {
  int s = S(h, 20);
  int cy = (tab.top + tab.bottom) / 2;
  return {tab.right - S(h, 6) - s, cy - s / 2, tab.right - S(h, 6), cy + s / 2};
}

void PaintStrip(HWND h, HDC dc, TabStrip* ts) {
  const Palette& p = Pal();
  RECT cr;
  GetClientRect(h, &cr);
  FillSolid(dc, cr, p.docTabs);
  StripLayout(h, ts);
  SetBkMode(dc, TRANSPARENT);
  int dpi = Dpi(h);
  HFONT f = UiFont(dpi, 9), icon = CreateFontW(-MulDiv(8, dpi, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, IconFontName());
  HGDIOBJ of = SelectObject(dc, f);
  for (size_t i = 0; i < g_frames.size(); i++) {
    Frame* fr = g_frames[i];
    RECT r = ts->rects[i];
    bool active = fr == ts->owner, hot = ts->hot == (int)i;
    if (active || hot) {
      RECT bg = {r.left, r.top, r.right, r.bottom + S(h, 10)};
      FillRound(dc, bg, S(h, 12), active ? p.ribbon : p.docTabHover, active ? p.ribbon : p.docTabHover);
    } else if (i + 1 < g_frames.size() && g_frames[i + 1] != ts->owner && ts->hot != (int)i + 1) {
      RECT sep = {r.right - 1, r.top + S(h, 8), r.right, r.bottom - S(h, 6)};
      FillSolid(dc, sep, p.separator);
    }
    int kind = KindIndex(fr->kind());
    int is = S(h, 16);
    HICON ic = KindIcon(kind, is);
    int cy = (r.top + r.bottom) / 2;
    if (ic) DrawIconEx(dc, r.left + S(h, 10), cy - is / 2, ic, is, is, 0, nullptr, DI_NORMAL);
    RECT cl = CloseRect(h, r);
    RECT tr2 = {r.left + S(h, 32), r.top, cl.left - S(h, 2), r.bottom};
    SetTextColor(dc, active ? p.text : p.textDim);
    std::wstring t = fr->TabTitle();
    DrawTextW(dc, t.c_str(), -1, &tr2, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    bool dirty = fr->Dirty();
    bool showClose = active || hot;
    if (hot && ts->hotPart == 1) FillRound(dc, cl, S(h, 6), p.hover, p.hover);
    SelectObject(dc, icon);
    SetTextColor(dc, p.textDim);
    if (dirty && !(hot && ts->hotPart == 1)) {
      SelectObject(dc, f);
      DrawTextW(dc, L"\u25CF", -1, &cl, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    } else if (showClose) DrawTextW(dc, L"\uE711", -1, &cl, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, f);
  }
  if (ts->hot == -2) FillRound(dc, ts->plus, S(h, 6), p.docTabHover, p.docTabHover);
  SelectObject(dc, icon);
  SetTextColor(dc, p.text);
  RECT pr = ts->plus;
  DrawTextW(dc, L"\uE710", -1, &pr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
  SelectObject(dc, of);
  DeleteObject(f);
  DeleteObject(icon);
}

void StripHit(HWND h, TabStrip* ts, POINT p, int& idx, int& part) {
  StripLayout(h, ts);
  idx = -1;
  part = 0;
  if (PtInRect(&ts->plus, p)) { idx = -2; part = 2; return; }
  for (size_t i = 0; i < ts->rects.size(); i++)
    if (PtInRect(&ts->rects[i], p)) {
      idx = (int)i;
      RECT cl = CloseRect(h, ts->rects[i]);
      part = PtInRect(&cl, p) ? 1 : 0;
      return;
    }
}

void CloseDoc(Frame* fr) {
  HWND h = fr->hwnd();
  if (fr->Dirty() && !IsWindowVisible(h)) ActivateDoc(h);
  PostMessageW(h, WM_CLOSE, 0, 0);
}

void NewMenu(HMENU m) {
  AppendMenuStr(m, CMD_NEW_DOC, tr(L"New &Document", L"新建文字文档(&D)"));
  AppendMenuStr(m, CMD_NEW_SHEET, tr(L"New &Spreadsheet", L"新建表格(&S)"));
  AppendMenuStr(m, CMD_NEW_SLIDES, tr(L"New &Presentation", L"新建演示文稿(&P)"));
  AppendMenuStr(m, CMD_NEW_TEMPLATE, tr(L"New from &Template...", L"从模板新建(&T)..."));
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  AppendMenuStr(m, CMD_OPEN, tr(L"&Open...", L"打开(&O)..."));
  AppendMenuStr(m, CMD_HOME, tr(L"Start &Page", L"首页(&P)"));
}

LRESULT CALLBACK StripProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  TabStrip* ts = (TabStrip*)GetWindowLongPtrW(h, GWLP_USERDATA);
  if (m == WM_NCCREATE) {
    ts = new TabStrip();
    ts->owner = (Frame*)((CREATESTRUCTW*)l)->lpCreateParams;
    SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)ts);
  }
  if (!ts) return DefWindowProcW(h, m, w, l);
  switch (m) {
    case WM_CREATE:
      ts->tip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0, 0, 0, 0, h, nullptr, nullptr, nullptr);
      SendMessageW(ts->tip, TTM_SETMAXTIPWIDTH, 0, S(h, 500));
      return 0;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(h, &ps);
      RECT cr;
      GetClientRect(h, &cr);
      if (cr.right > 0 && cr.bottom > 0) {
        HDC mdc = CreateCompatibleDC(dc);
        HBITMAP bmp = CreateCompatibleBitmap(dc, cr.right, cr.bottom);
        HGDIOBJ ob = SelectObject(mdc, bmp);
        PaintStrip(h, mdc, ts);
        BitBlt(dc, 0, 0, cr.right, cr.bottom, mdc, 0, 0, SRCCOPY);
        SelectObject(mdc, ob);
        DeleteObject(bmp);
        DeleteDC(mdc);
      }
      EndPaint(h, &ps);
      return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEMOVE: {
      POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
      int i, part;
      StripHit(h, ts, p, i, part);
      if (i != ts->hot || part != ts->hotPart) { ts->hot = i; ts->hotPart = part; InvalidateRect(h, nullptr, FALSE); }
      if (!ts->tracking) {
        TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, h, 0};
        TrackMouseEvent(&tme);
        ts->tracking = true;
      }
      return 0;
    }
    case WM_MOUSELEAVE: ts->tracking = false; ts->hot = -1; InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_LBUTTONDOWN: {
      POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
      int i, part;
      StripHit(h, ts, p, i, part);
      if (i == -2) {
        HMENU pm = CreatePopupMenu();
        NewMenu(pm);
        POINT sp = {ts->plus.left, ts->plus.bottom};
        ClientToScreen(h, &sp);
        HWND top = ts->owner->hwnd();
        int r = ts->owner->rb.PopupMenu(pm, sp.x, sp.y);
        DestroyMenu(pm);
        if (r) PostMessageW(top, WM_COMMAND, r, 0);
        return 0;
      }
      if (i >= 0 && part == 0) {
        HWND target = g_frames[i]->hwnd();
        if (target != ts->owner->hwnd()) ActivateDoc(target);
        return 0;
      }
      ts->pressed = i;
      ts->pressedPart = part;
      return 0;
    }
    case WM_LBUTTONUP: case WM_MBUTTONUP: {
      POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
      int i, part;
      StripHit(h, ts, p, i, part);
      bool close = i >= 0 && ((m == WM_LBUTTONUP && part == 1 && ts->pressed == i && ts->pressedPart == 1) || m == WM_MBUTTONUP);
      ts->pressed = -1;
      if (close) CloseDoc(g_frames[i]);
      return 0;
    }
    case WM_LBUTTONDBLCLK: {
      POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
      int i, part;
      StripHit(h, ts, p, i, part);
      if (i == -1) PostMessageW(ts->owner->hwnd(), WM_COMMAND, KindIndex(ts->owner->kind()) == 2 ? CMD_NEW_SHEET : KindIndex(ts->owner->kind()) == 3 ? CMD_NEW_SLIDES : CMD_NEW_DOC, 0);
      return 0;
    }
    case WM_RBUTTONUP: {
      POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
      int i, part;
      StripHit(h, ts, p, i, part);
      HMENU pm = CreatePopupMenu();
      enum { C_CLOSE = 1, C_OTHERS = 2 };
      if (i >= 0) {
        AppendMenuStr(pm, C_CLOSE, tr(L"&Close", L"关闭(&C)"));
        AppendMenuStr(pm, C_OTHERS, tr(L"Close &Other Tabs", L"关闭其他标签(&O)"));
        AppendMenuW(pm, MF_SEPARATOR, 0, nullptr);
      }
      NewMenu(pm);
      AppendMenuW(pm, MF_SEPARATOR, 0, nullptr);
      AppendMenuW(pm, MF_STRING | (TabsEnabled() ? MF_CHECKED : 0), CMD_TABS_TOGGLE, tr(L"Show Documents as &Tabs", L"以标签形式显示文档(&T)"));
      POINT sp = p;
      ClientToScreen(h, &sp);
      HWND top = ts->owner->hwnd();
      Frame* target = i >= 0 ? g_frames[i] : nullptr;
      HWND targetWnd = target ? target->hwnd() : nullptr;
      int r = ts->owner->rb.PopupMenu(pm, sp.x, sp.y);
      DestroyMenu(pm);
      if (r == C_CLOSE && targetWnd) { if (Frame* f = FindFrame(targetWnd)) CloseDoc(f); }
      else if (r == C_OTHERS && targetWnd) {
        std::vector<HWND> others;
        for (Frame* f : g_frames) if (f->hwnd() != targetWnd) others.push_back(f->hwnd());
        if (Frame* f = FindFrame(targetWnd)) if (!IsWindowVisible(targetWnd)) { (void)f; ActivateDoc(targetWnd); }
        for (HWND o : others) PostMessageW(o, WM_CLOSE, 0, 0);
      } else if (r) PostMessageW(top, WM_COMMAND, r, 0);
      return 0;
    }
    case WM_NOTIFY: {
      NMHDR* nm = (NMHDR*)l;
      if (nm->hwndFrom == ts->tip && nm->code == TTN_GETDISPINFOW) {
        NMTTDISPINFOW* di = (NMTTDISPINFOW*)l;
        static std::wstring buf;
        size_t i = di->hdr.idFrom - 1;
        buf.clear();
        if (i < g_frames.size()) {
          Frame* f = g_frames[i];
          std::wstring p = f->docPath ? f->docPath() : L"";
          buf = p.empty() ? f->TabTitle() : p;
        }
        di->lpszText = (LPWSTR)buf.c_str();
      }
      return 0;
    }
    case WM_NCDESTROY:
      if (ts->tip) DestroyWindow(ts->tip);
      delete ts;
      SetWindowLongPtrW(h, GWLP_USERDATA, 0);
      return 0;
  }
  return DefWindowProcW(h, m, w, l);
}

// ------------------------------------------------------------------ status bar

struct StatusState { std::vector<int> parts; std::vector<std::wstring> texts; HFONT font = nullptr; int dpi = 0; };

LRESULT CALLBACK StatusProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  StatusState* st = (StatusState*)GetWindowLongPtrW(h, GWLP_USERDATA);
  if (m == WM_NCCREATE) {
    st = new StatusState();
    st->parts = {-1};
    st->texts.resize(1);
    SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)st);
  }
  if (!st) return DefWindowProcW(h, m, w, l);
  switch (m) {
    case SB_SETPARTS: {
      int n = std::clamp((int)w, 1, 64);
      const int* p = (const int*)l;
      st->parts.assign(p, p + n);
      st->texts.resize(n);
      InvalidateRect(h, nullptr, FALSE);
      return TRUE;
    }
    case SB_SETTEXTW: {
      size_t i = LOBYTE(LOWORD(w));
      if (i >= st->texts.size()) st->texts.resize(i + 1);
      std::wstring t = l ? (const wchar_t*)l : L"";
      if (st->texts[i] != t) { st->texts[i] = t; InvalidateRect(h, nullptr, FALSE); }
      return TRUE;
    }
    case SB_GETTEXTW: case SB_GETTEXTLENGTHW: {
      size_t i = LOBYTE(LOWORD(w));
      std::wstring t = i < st->texts.size() ? st->texts[i] : L"";
      if (m == SB_GETTEXTW && l) wcscpy_s((wchar_t*)l, t.size() + 1, t.c_str());
      return MAKELONG(t.size(), 0);
    }
    case SB_GETPARTS: {
      int n = (int)st->parts.size();
      if (l) for (int i = 0; i < std::min<int>(n, (int)w); i++) ((int*)l)[i] = st->parts[i];
      return n;
    }
    case WM_SIZE: {
      HWND p = GetParent(h);
      RECT pc, wr;
      GetClientRect(p, &pc);
      GetWindowRect(h, &wr);
      MapWindowPoints(nullptr, p, (POINT*)&wr, 2);
      int sh = S(h, 26);
      RECT want = {0, pc.bottom - sh, pc.right, pc.bottom};
      if (!EqualRect(&want, &wr)) SetWindowPos(h, nullptr, want.left, want.top, want.right - want.left, sh, SWP_NOZORDER | SWP_NOACTIVATE);
      InvalidateRect(h, nullptr, FALSE);
      return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(h, &ps);
      RECT cr;
      GetClientRect(h, &cr);
      const Palette& p = Pal();
      int dpi = Dpi(h);
      if (st->dpi != dpi || !st->font) {
        if (st->font) DeleteObject(st->font);
        st->font = UiFont(dpi, 9);
        st->dpi = dpi;
      }
      HDC mdc = CreateCompatibleDC(dc);
      HBITMAP bmp = CreateCompatibleBitmap(dc, std::max<LONG>(1, cr.right), std::max<LONG>(1, cr.bottom));
      HGDIOBJ ob = SelectObject(mdc, bmp);
      FillSolid(mdc, cr, p.status);
      RECT line = {0, 0, cr.right, 1};
      FillSolid(mdc, line, p.panelBorder);
      SetBkMode(mdc, TRANSPARENT);
      SetTextColor(mdc, p.statusText);
      HGDIOBJ of = SelectObject(mdc, st->font);
      int x = MulDiv(12, dpi, 96);
      for (size_t i = 0; i < st->parts.size(); i++) {
        int right = st->parts[i] < 0 ? cr.right - MulDiv(12, dpi, 96) : st->parts[i];
        RECT r = {x, 1, right - MulDiv(8, dpi, 96), cr.bottom};
        if (i < st->texts.size()) DrawTextW(mdc, st->texts[i].c_str(), -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        x = right + MulDiv(4, dpi, 96);
      }
      SelectObject(mdc, of);
      BitBlt(dc, 0, 0, cr.right, cr.bottom, mdc, 0, 0, SRCCOPY);
      SelectObject(mdc, ob);
      DeleteObject(bmp);
      DeleteDC(mdc);
      EndPaint(h, &ps);
      return 0;
    }
    case WM_NCDESTROY:
      if (st->font) DeleteObject(st->font);
      delete st;
      SetWindowLongPtrW(h, GWLP_USERDATA, 0);
      return 0;
  }
  return DefWindowProcW(h, m, w, l);
}

void RegisterClasses() {
  static bool done = false;
  if (done) return;
  WNDCLASSW wc = {};
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
  wc.style = CS_DBLCLKS;
  wc.lpfnWndProc = StripProc;
  wc.lpszClassName = kTabsClass;
  RegisterClassW(&wc);
  wc.style = 0;
  wc.lpfnWndProc = StatusProc;
  wc.lpszClassName = QCSD_STATUSCLASS;
  RegisterClassW(&wc);
  const struct { int id; const wchar_t* g; } glyphs[] = {
      {CMD_NEW_DOC, L"\uE8A5"}, {CMD_NEW_SHEET, L"\uE80A"}, {CMD_NEW_SLIDES, L"\uE7F4"}, {CMD_OPEN, L"\uE8E5"}, {CMD_SAVE, L"\uE74E"},
      {CMD_SAVEAS, L"\uE792"}, {CMD_EXPORT_PDF, L"\uEA90"}, {CMD_PRINT, L"\uE749"}, {CMD_PREVIEW, L"\uE7C3"}, {CMD_PROPS, L"\uE946"},
      {CMD_CLOSE, L"\uE711"}, {CMD_HOME, L"\uE80F"}, {CMD_ABOUT, L"\uE946"}, {CMD_LICENSE, L"\uE8F1"}, {CMD_TABS_TOGGLE, L"\uE8A7"},
      {CMD_OPEN_PDF, L"\uEA90"}};
  for (auto& g : glyphs) SetMenuGlyph(g.id, g.g);
  done = true;
}

}  // namespace

// ------------------------------------------------------------------ Frame

Frame::~Frame() {
  // normally unregistered in WM_DESTROY; guard against early deletion
  g_frames.erase(std::remove(g_frames.begin(), g_frames.end(), this), g_frames.end());
}

void Frame::Create(HWND top, DocKind kind, bool headless) {
  RegisterClasses();
  top_ = top;
  kind_ = kind;
  headless_ = headless;
  rb.Create(top, KindIndex(kind));
  rb.onHeightChanged = [this]() {
    RECT rc;
    GetClientRect(top_, &rc);
    SendMessageW(top_, WM_SIZE, SIZE_RESTORED, MAKELPARAM(rc.right, rc.bottom));
  };
  rb.SetFileMenu([this]() {
    HMENU m = fileMenu ? fileMenu() : BuildFileMenu(true);
    if (pageSetup && GetMenuState(m, CMD_PAGE_SETUP, MF_BYCOMMAND) == (UINT)-1 && GetMenuState(m, CMD_PRINT, MF_BYCOMMAND) != (UINT)-1)
      InsertMenuW(m, CMD_PRINT, MF_BYCOMMAND | MF_STRING, CMD_PAGE_SETUP, tr(L"Page Set&up...", L"页面设置(&U)..."));
    AppendShellMenu(m);
    return m;
  });
  rb.Quick(CMD_SAVE, L"\uE74E", tr(L"Save", L"保存"));
  rb.Quick(CMD_UNDO, L"\uE7A7", tr(L"Undo", L"撤销"));
  rb.Quick(CMD_REDO, L"\uE7A6", tr(L"Redo", L"恢复"));
  SetWindowSubclass(top, Subclass, 1, (DWORD_PTR)this);
  if (headless) return;
  tabs_ = CreateWindowExW(0, kTabsClass, L"", WS_CHILD | (TabsEnabled() ? WS_VISIBLE : 0) | WS_CLIPSIBLINGS, 0, 0, 10, 10, top, nullptr,
                          GetModuleHandleW(nullptr), this);
  g_frames.push_back(this);
  ApplyDarkTitleBar(top);
  SyncShellChecks();
  InvalidateAllStrips();
}

int Frame::Layout(int width) {
  int y = 0;
  if (tabs_) {
    if (TabsEnabled()) {
      int th = MulDiv(36, Dpi(top_), 96);
      SetWindowPos(tabs_, nullptr, 0, 0, width, th, SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
      InvalidateRect(tabs_, nullptr, FALSE);
      y = th;
    } else ShowWindow(tabs_, SW_HIDE);
  }
  int rh = rb.Layout(width);
  SetWindowPos(rb.hwnd(), nullptr, 0, y, width, rh, SWP_NOZORDER | SWP_NOACTIVATE);
  return y + rh;
}

void Frame::AddViewGroup() {
  rb.Group(tr(L"Window", L"窗口"));
  rb.Large(0, L"\uE790", tr(L"Theme", L"主题"), tr(L"Light or dark application theme", L"浅色或深色应用主题"), 0,
           {{CMD_THEME_SYSTEM, tr(L"Follow Windows", L"跟随 Windows")}, {CMD_THEME_LIGHT, tr(L"Light", L"浅色")}, {CMD_THEME_DARK, tr(L"Dark", L"深色")}});
  rb.Large(0, L"\uE774", tr(L"Language", L"语言"), tr(L"User interface language (restarts QCOM-SmartDesk)", L"界面语言（将重启 QCOM-SmartDesk）"), 0,
           {{CMD_LANG_SYSTEM, tr(L"Follow Windows", L"跟随 Windows")}, {CMD_LANG_ZH, L"中文"}, {CMD_LANG_EN, L"English"}});
  rb.Small(CMD_TABS_TOGGLE, L"\uE8A7", tr(L"Document Tabs", L"文档标签"), tr(L"Show all documents as tabs of one window", L"将所有文档显示为同一窗口中的标签"));
  rb.Small(CMD_RIBBON_TOGGLE, L"\uE70E", tr(L"Collapse Ribbon", L"折叠功能区"));
  rb.Small(CMD_HOME, L"\uE80F", tr(L"Start Page", L"首页"));
  SyncShellChecks();
}

bool Frame::Dirty() const {
  wchar_t b[8] = {};
  GetWindowTextW(top_, b, 8);
  return b[0] == L'*';
}

std::wstring Frame::TabTitle() const {
  int n = GetWindowTextLengthW(top_);
  std::wstring t(n + 1, 0);
  GetWindowTextW(top_, t.data(), n + 1);
  t.resize(n);
  if (!t.empty() && t[0] == L'*') t.erase(0, t.size() > 1 && t[1] == L' ' ? 2 : 1);
  size_t k = t.rfind(L" - QCOM-SmartDesk");
  if (k != std::wstring::npos && k > 0) t.resize(k);
  return t;
}

void Frame::OnDestroy() {
  if (!headless_) {
    auto it = std::find(g_frames.begin(), g_frames.end(), this);
    if (it != g_frames.end()) {
      // DestroyWindow hides the window before WM_DESTROY: show a neighbour when no document of
      // the group stays visible.
      if (!g_shutdown && TabsEnabled() && !VisibleDoc(top_)) {
        size_t i = it - g_frames.begin();
        Frame* next = i + 1 < g_frames.size() ? g_frames[i + 1] : i > 0 ? g_frames[i - 1] : nullptr;
        if (next && !IsWindowVisible(next->hwnd())) {
          MovePlacement(top_, next->hwnd());
          SetForegroundWindow(next->hwnd());
          g_lastActive = next->hwnd();
        }
      }
      g_frames.erase(std::find(g_frames.begin(), g_frames.end(), this));
    }
    if (g_lastActive == top_) g_lastActive = nullptr;
    InvalidateAllStrips();
    AutoSaveForget(top_);  // closed normally: drop its recovery copy
  }
  if (tabs_) DestroyWindow(tabs_);
  tabs_ = nullptr;
  if (rb.hwnd()) DestroyWindow(rb.hwnd());
}

LRESULT CALLBACK Frame::Subclass(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR ref) {
  Frame* f = (Frame*)ref;
  LRESULT mr = 0;
  if (ThemedMenuMessage(h, m, w, l, &mr)) return mr;
  if (m == ThemeChangedMsg()) {
    if (!f->headless_) {
      ApplyThemeToTree(h);
      f->rb.OnThemeChanged();
      SyncShellChecks();
      RedrawWindow(h, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_FRAME);
    }
    return 0;
  }
  switch (m) {
    case WM_COMMAND:
      if (l == 0 || (HWND)l == f->rb.hwnd()) {
        int id = LOWORD(w);
        if (id == CMD_RIBBON_TOGGLE) { f->rb.SetCollapsed(!f->rb.Collapsed()); return 0; }
        if (id == CMD_FILE_MENU) { f->rb.ShowFileMenu(); return 0; }
        if (id == CMD_PREVIEW && f->pages) {  // common print preview window
          std::unique_ptr<PageSource> pg(f->pages());
          if (pg) ShowPrintPreview(h, *pg, f->TabTitle());
          return 0;
        }
        if (id == CMD_PAGE_SETUP && f->pageSetup) {
          PageSetupInfo ps;
          if (f->pageSetup(ps, false) && PageSetupDialog(h, ps)) f->pageSetup(ps, true);
          return 0;
        }
        if (HandleShellCommand(h, id)) return 0;
      }
      break;
    case WM_SETTEXT: {
      LRESULT r = DefSubclassProc(h, m, w, l);
      std::wstring t = l ? (const wchar_t*)l : L"";
      if (t != f->lastTitle_) { f->lastTitle_ = t; InvalidateAllStrips(); }
      return r;
    }
    case WM_GETMINMAXINFO: {
      LRESULT r = DefSubclassProc(h, m, w, l);
      if (!f->headless_ && f->rb.hwnd()) {
        MINMAXINFO* mi = (MINMAXINFO*)l;
        RECT wr, cr;
        GetWindowRect(h, &wr);
        GetClientRect(h, &cr);
        int dx = (wr.right - wr.left) - cr.right, dy = (wr.bottom - wr.top) - cr.bottom;
        int dpi = Dpi(h);
        mi->ptMinTrackSize.x = std::max<LONG>(mi->ptMinTrackSize.x, f->rb.MinWidth() + dx);
        mi->ptMinTrackSize.y = std::max<LONG>(mi->ptMinTrackSize.y, MulDiv(400, dpi, 96) + dy);
      }
      return r;
    }
    case WM_ACTIVATE:
      if (LOWORD(w) != WA_INACTIVE && !f->headless_) g_lastActive = h;
      break;
    case WM_SETTINGCHANGE:
      if (l && wcscmp((const wchar_t*)l, L"ImmersiveColorSet") == 0) RefreshSystemTheme();
      break;
    case WM_DPICHANGED: {
      f->rb.SetDpi(HIWORD(w));
      RECT* r = (RECT*)l;
      SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
      RECT rc;
      GetClientRect(h, &rc);
      SendMessageW(h, WM_SIZE, SIZE_RESTORED, MAKELPARAM(rc.right, rc.bottom));
      return 0;
    }
    case WM_ERASEBKGND:
      if (f->eraseBackground) {
        RECT rc;
        GetClientRect(h, &rc);
        FillSolid((HDC)w, rc, Pal().chrome);
        return 1;
      }
      break;
    case WM_DESTROY:
      f->OnDestroy();
      RemoveWindowSubclass(h, Subclass, 1);
      return DefSubclassProc(h, m, w, l);
  }
  return DefSubclassProc(h, m, w, l);
}

// ------------------------------------------------------------------ documents

std::vector<HWND> DocWindows() {
  std::vector<HWND> v;
  for (Frame* f : g_frames) v.push_back(f->hwnd());
  return v;
}

bool TabsEnabled() {
  if (g_tabsOn < 0) g_tabsOn = GetSettingInt(L"Tabs", 1) ? 1 : 0;
  return g_tabsOn == 1;
}

void SetTabsEnabled(bool on, HWND keep) {
  if (on == TabsEnabled()) return;
  g_tabsOn = on ? 1 : 0;
  SetSettingInt(L"Tabs", on ? 1 : 0);
  if (on) {
    if (!FindFrame(keep) || !IsWindowVisible(keep)) keep = VisibleDoc(nullptr);
    for (Frame* f : g_frames)
      if (f->hwnd() != keep) ShowWindow(f->hwnd(), SW_HIDE);
  } else {
    int k = 0;
    for (Frame* f : g_frames) {
      if (IsWindowVisible(f->hwnd())) continue;
      WINDOWPLACEMENT wp = {sizeof(wp)};
      GetWindowPlacement(f->hwnd(), &wp);
      int d = MulDiv(28 * (++k % 8), Dpi(f->hwnd()), 96);
      OffsetRect(&wp.rcNormalPosition, d, d);
      wp.showCmd = SW_SHOWNOACTIVATE;
      SetWindowPlacement(f->hwnd(), &wp);
    }
    if (keep && IsWindow(keep)) SetForegroundWindow(keep);
  }
  SyncShellChecks();
  RelayoutAll();
}

void ShowDocWindow(HWND h) {
  ApplyThemeToTree(h);
  HWND cur = TabsEnabled() ? VisibleDoc(h) : nullptr;
  if (!cur || !FindFrame(h)) {
    ShowWindow(h, SW_SHOWMAXIMIZED);
    g_lastActive = h;
    return;
  }
  ActivateDoc(h);
}

void ActivateDoc(HWND h) {
  if (!IsWindow(h)) return;
  if (!TabsEnabled()) {
    if (IsIconic(h)) ShowWindow(h, SW_RESTORE);
    else if (!IsWindowVisible(h)) ShowWindow(h, SW_SHOW);
    SetForegroundWindow(h);
    return;
  }
  HWND cur = VisibleDoc(h);
  if (!cur) {
    ShowWindow(h, IsIconic(h) ? SW_RESTORE : IsWindowVisible(h) ? SW_SHOW : SW_SHOWMAXIMIZED);
    SetForegroundWindow(h);
    g_lastActive = h;
    return;
  }
  MovePlacement(cur, h);
  SetForegroundWindow(h);
  // hide every other document of the group (normally just 'cur')
  for (Frame* f : g_frames)
    if (f->hwnd() != h && IsWindowVisible(f->hwnd())) ShowWindow(f->hwnd(), SW_HIDE);
  g_lastActive = h;
  InvalidateAllStrips();
}

// ------------------------------------------------------------------ shell commands

void AppendShellMenu(HMENU m) {
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  HMENU lang = CreatePopupMenu();
  AppendMenuStr(lang, CMD_LANG_SYSTEM, tr(L"Follow &Windows", L"跟随 Windows(&W)"));
  AppendMenuStr(lang, CMD_LANG_ZH, L"中文 (&C)");
  AppendMenuStr(lang, CMD_LANG_EN, L"English (&E)");
  CheckMenuRadioItem(lang, CMD_LANG_SYSTEM, CMD_LANG_EN, CMD_LANG_SYSTEM + GetLanguageSetting(), MF_BYCOMMAND);
  AppendMenuW(m, MF_POPUP, (UINT_PTR)lang, tr(L"&Language", L"语言(&L)"));
  HMENU th = CreatePopupMenu();
  AppendMenuStr(th, CMD_THEME_SYSTEM, tr(L"Follow &Windows", L"跟随 Windows(&W)"));
  AppendMenuStr(th, CMD_THEME_LIGHT, tr(L"&Light", L"浅色(&L)"));
  AppendMenuStr(th, CMD_THEME_DARK, tr(L"&Dark", L"深色(&D)"));
  CheckMenuRadioItem(th, CMD_THEME_SYSTEM, CMD_THEME_DARK, CMD_THEME_SYSTEM + (int)GetThemeMode(), MF_BYCOMMAND);
  AppendMenuW(m, MF_POPUP, (UINT_PTR)th, tr(L"&Theme", L"主题(&T)"));
  AppendMenuW(m, MF_STRING | (TabsEnabled() ? MF_CHECKED : 0), CMD_TABS_TOGGLE, tr(L"Document Ta&bs", L"文档标签(&B)"));
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  if (GetMenuState(m, CMD_HOME, MF_BYCOMMAND) == (UINT)-1) AppendMenuStr(m, CMD_HOME, tr(L"Start &Page", L"首页(&P)"));
  AppendMenuStr(m, CMD_RECOVERY, tr(L"&Recover Documents...", L"恢复文档(&R)..."), MF_STRING | (PendingRecovery().empty() ? MF_GRAYED : 0));
  AppendMenuStr(m, CMD_OPTIONS, tr(L"&Options...", L"选项(&O)..."));
  AppendMenuStr(m, CMD_LICENSE, tr(L"Licen&se", L"许可证(&S)"));
  AppendMenuStr(m, CMD_ABOUT, tr(L"&About QCOM-SmartDesk", L"关于 QCOM-SmartDesk(&A)"));
}

bool HandleShellCommand(HWND owner, int id) {
  switch (id) {
    case CMD_LANG_SYSTEM: case CMD_LANG_ZH: case CMD_LANG_EN: ChangeLanguage(owner, id - CMD_LANG_SYSTEM); return true;
    case CMD_THEME_SYSTEM: case CMD_THEME_LIGHT: case CMD_THEME_DARK: SetThemeMode((ThemeMode)(id - CMD_THEME_SYSTEM)); return true;
    case CMD_TABS_TOGGLE: SetTabsEnabled(!TabsEnabled(), owner); return true;
    case CMD_OPEN_PDF: {
      std::wstring p = OpenFileDlg(owner, L"PDF (*.pdf)|*.pdf|");
      if (!p.empty()) OpenPdf(p);
      return true;
    }
    case CMD_NEW_TEMPLATE: ShowTemplateGallery(owner, FindFrame(owner) ? FindFrame(owner)->kind() : DocKind::Unknown); return true;
    case CMD_OPTIONS: ShowOptionsDialog(owner); return true;
    case CMD_RECOVERY: ShowRecoveryDialog(owner); return true;
    case CMD_NEXT_DOC: case CMD_PREV_DOC: {
      if (g_frames.size() < 2) return true;
      int i = 0;
      for (size_t k = 0; k < g_frames.size(); k++)
        if (g_frames[k]->hwnd() == owner) i = (int)k;
      int n = (int)g_frames.size();
      i = (i + (id == CMD_NEXT_DOC ? 1 : n - 1)) % n;
      ActivateDoc(g_frames[i]->hwnd());
      return true;
    }
  }
  return false;
}

int GetLanguageSetting() {
  DWORD v = GetSettingInt(L"Language", 0);
  return v <= 2 ? (int)v : 0;
}

void ApplyLanguageSetting() {
  int s = GetLanguageSetting();
  if (s == 1) SetLanguage(1);
  else if (s == 2) SetLanguage(0);
}

void ChangeLanguage(HWND owner, int setting) {
  if (setting == GetLanguageSetting()) return;
  SetSettingInt(L"Language", setting);
  for (Frame* f : g_frames)
    for (int i = 0; i < 3; i++) f->rb.SetChecked(CMD_LANG_SYSTEM + i, setting == i);
  bool zh = setting == 1 || (setting == 0 && PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_CHINESE);
  if (zh == IsChinese()) return;
  int r = MessageBoxW(owner, tr(L"The new language takes effect after QCOM-SmartDesk restarts.\nRestart now? Open documents are reopened (you are asked to save changes first).\n\n新的界面语言将在 QCOM-SmartDesk 重启后生效。现在重启吗？",
                                L"新的界面语言将在 QCOM-SmartDesk 重启后生效。\n现在重启吗？已打开的文档会重新打开（会先询问是否保存更改）。\n\nThe new language takes effect after QCOM-SmartDesk restarts. Restart now?"),
                      L"QCOM-SmartDesk", MB_YESNO | MB_ICONQUESTION);
  if (r == IDYES) PostThreadMessageW(GetCurrentThreadId(), RestartMsg(), 0, 0);
}

bool IsRestartMessage(const MSG& msg) { return msg.hwnd == nullptr && msg.message == RestartMsg(); }

Frame* FrameOf(HWND h) { return FindFrame(h); }

bool RestartApp(HWND owner) {
  static bool busy = false;
  if (busy) return false;
  busy = true;
  std::vector<HWND> wins = DocWindows();
  std::vector<std::wstring> files;
  for (HWND h : wins) {
    Frame* f = FindFrame(h);
    if (!f) continue;
    if (f->Dirty()) ActivateDoc(h);
    if (f->confirmClose && !f->confirmClose()) { busy = false; return false; }
    if (!(f = FindFrame(h))) continue;
    std::wstring p = f->docPath ? f->docPath() : L"";
    if (!p.empty() && GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) files.push_back(p);
  }
  wchar_t exe[MAX_PATH * 2];
  GetModuleFileNameW(nullptr, exe, MAX_PATH * 2);
  std::wstring cmd = L"\"" + std::wstring(exe) + L"\"";
  for (auto& p : files) cmd += L" \"" + p + L"\"";
  STARTUPINFOW si = {sizeof(si)};
  PROCESS_INFORMATION pi = {};
  if (!CreateProcessW(exe, &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
    ErrorBox(owner, tr(L"Could not restart QCOM-SmartDesk.", L"无法重启 QCOM-SmartDesk。"));
    busy = false;
    return false;
  }
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  g_shutdown = true;
  for (HWND h : DocWindows())
    if (IsWindow(h)) DestroyWindow(h);
  CloseHome();
  return true;
}

}  // namespace qcsd
