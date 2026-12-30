// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// Shared print dialog (printer, properties, copies / collate, page range, orientation, live
// preview), the print preview window (page navigation, zoom, fit) and the Page Setup dialog.
#include "services.h"
#include "forms.h"
#include "theme.h"
#include <winspool.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <set>

namespace qcsd {

namespace {

// ------------------------------------------------------------------ page ranges

// "1-3, 5, 8-" -> zero-based page indices (sorted, unique, within [0, n)). Empty text = all.
bool ParsePageRange(const std::wstring& s, int n, std::vector<int>& out) {
  out.clear();
  std::wstring t;
  for (wchar_t c : s) if (c != L' ') t += (c == L';' || c == L'\uFF0C') ? L',' : c;
  if (t.empty()) { for (int i = 0; i < n; i++) out.push_back(i); return n > 0; }
  std::set<int> pages;
  size_t p = 0;
  while (p <= t.size()) {
    size_t e = t.find(L',', p);
    if (e == std::wstring::npos) e = t.size();
    std::wstring part = t.substr(p, e - p);
    p = e + 1;
    if (part.empty()) { if (e >= t.size()) break; continue; }
    size_t d = part.find(L'-');
    int a, b;
    if (d == std::wstring::npos) a = b = _wtoi(part.c_str());
    else {
      a = d == 0 ? 1 : _wtoi(part.substr(0, d).c_str());
      b = d + 1 >= part.size() ? n : _wtoi(part.substr(d + 1).c_str());
    }
    if (a < 1 || b < a) return false;
    for (int k = a; k <= std::min(b, n); k++) pages.insert(k - 1);
    if (e >= t.size()) break;
  }
  out.assign(pages.begin(), pages.end());
  return !out.empty();
}

// ------------------------------------------------------------------ printers

std::vector<std::wstring> Printers() {
  std::vector<std::wstring> v;
  DWORD need = 0, cnt = 0;
  EnumPrintersW(PRINTER_ENUM_LOCAL | PRINTER_ENUM_CONNECTIONS, nullptr, 4, nullptr, 0, &need, &cnt);
  if (!need) return v;
  std::vector<uint8_t> buf(need);
  if (!EnumPrintersW(PRINTER_ENUM_LOCAL | PRINTER_ENUM_CONNECTIONS, nullptr, 4, buf.data(), need, &need, &cnt)) return v;
  PRINTER_INFO_4W* pi = (PRINTER_INFO_4W*)buf.data();
  for (DWORD i = 0; i < cnt; i++) v.push_back(pi[i].pPrinterName);
  std::sort(v.begin(), v.end());
  return v;
}

std::wstring DefaultPrinter() {
  wchar_t buf[512];
  DWORD n = 512;
  if (GetDefaultPrinterW(buf, &n)) return buf;
  return L"";
}

std::vector<uint8_t> DevModeFor(HWND owner, const std::wstring& printer, bool prompt, const std::vector<uint8_t>* in) {
  std::vector<uint8_t> out;
  HANDLE hp = nullptr;
  if (!OpenPrinterW((LPWSTR)printer.c_str(), &hp, nullptr)) return out;
  LONG sz = DocumentPropertiesW(owner, hp, (LPWSTR)printer.c_str(), nullptr, nullptr, 0);
  if (sz > 0) {
    out.resize(sz);
    DWORD mode = DM_OUT_BUFFER;
    DEVMODEW* dmIn = nullptr;
    std::vector<uint8_t> inCopy;
    if (in && in->size() >= sizeof(DEVMODEW)) { inCopy = *in; dmIn = (DEVMODEW*)inCopy.data(); mode |= DM_IN_BUFFER; }
    if (prompt) mode |= DM_IN_PROMPT;
    LONG r = DocumentPropertiesW(owner, hp, (LPWSTR)printer.c_str(), (DEVMODEW*)out.data(), dmIn, mode);
    if (r != IDOK) out.clear();
  }
  ClosePrinter(hp);
  return out;
}

// Fits a page of size tw (twips) into a printable device page (same rule as gfx.cpp FitPage).
RECT FitOnPaper(HDC dc, SIZE tw) {
  int pw = GetDeviceCaps(dc, PHYSICALWIDTH), ph = GetDeviceCaps(dc, PHYSICALHEIGHT);
  int ox = GetDeviceCaps(dc, PHYSICALOFFSETX), oy = GetDeviceCaps(dc, PHYSICALOFFSETY);
  int dx = GetDeviceCaps(dc, LOGPIXELSX), dy = GetDeviceCaps(dc, LOGPIXELSY);
  if (pw <= 0) { pw = GetDeviceCaps(dc, HORZRES); ph = GetDeviceCaps(dc, VERTRES); ox = oy = 0; }
  double w = tw.cx * (double)dx / 1440.0, h = tw.cy * (double)dy / 1440.0;
  double s = std::min(1.0, std::min(pw / w, ph / h));
  if (w * s > pw * 1.01 || h * s > ph * 1.01 || s < 0.999) s = std::min(pw / w, ph / h);
  int rw = (int)(w * s), rh = (int)(h * s);
  RECT r;
  r.left = (pw - rw) / 2 - ox;
  r.top = (ph - rh) / 2 - oy;
  r.right = r.left + rw;
  r.bottom = r.top + rh;
  return r;
}

struct PrintSettings {
  std::wstring printer;
  std::vector<uint8_t> devmode;
  int copies = 1;
  bool collate = true;
  int orientation = 0;  // 0 automatic (by page shape), 1 portrait, 2 landscape
  std::vector<int> pages;
};

bool RunPrintJob(HWND owner, PageSource& src, const std::wstring& title, PrintSettings& ps) {
  std::vector<uint8_t> dmb = ps.devmode.empty() ? DevModeFor(owner, ps.printer, false, nullptr) : ps.devmode;
  DEVMODEW* dm = dmb.size() >= sizeof(DEVMODEW) ? (DEVMODEW*)dmb.data() : nullptr;
  SIZE tw = src.PageSizeTw();
  if (dm) {
    dm->dmFields |= DM_ORIENTATION;
    bool land = ps.orientation == 2 || (ps.orientation == 0 && tw.cx > tw.cy);
    dm->dmOrientation = land ? DMORIENT_LANDSCAPE : DMORIENT_PORTRAIT;
    dm->dmFields |= DM_COPIES;
    dm->dmCopies = 1;  // copies are produced by the job loop below
  }
  HDC dc = CreateDCW(L"WINSPOOL", ps.printer.c_str(), nullptr, dm);
  if (!dc) return false;
  std::wstring out;  // test hook: QCOM_SMARTDESK_PRINT_OUTPUT spools into a file (e.g. with Microsoft Print to PDF)
  wchar_t env[MAX_PATH * 2] = {0};
  if (GetEnvironmentVariableW(L"QCOM_SMARTDESK_PRINT_OUTPUT", env, MAX_PATH * 2)) out = env;
  DOCINFOW di = {sizeof(di)};
  di.lpszDocName = title.c_str();
  di.lpszOutput = out.empty() ? nullptr : out.c_str();
  bool ok = StartDocW(dc, &di) > 0;
  if (ok) {
    src.BeginJob(dc);
    int n = src.PageCount();
    std::vector<int> pages;
    for (int p : ps.pages) if (p < n) pages.push_back(p);
    if (ps.pages.empty()) for (int i = 0; i < n; i++) pages.push_back(i);
    std::vector<int> seq;
    int copies = std::max(1, std::min(999, ps.copies));
    if (ps.collate) for (int c = 0; c < copies; c++) seq.insert(seq.end(), pages.begin(), pages.end());
    else for (int p : pages) for (int c = 0; c < copies; c++) seq.push_back(p);
    for (int p : seq) {
      if (StartPage(dc) <= 0) { ok = false; break; }
      RECT rc = FitOnPaper(dc, src.PageSizeTw());
      SaveDC(dc);
      src.RenderPage(dc, p, rc);
      RestoreDC(dc, -1);
      if (EndPage(dc) <= 0) { ok = false; break; }
    }
    src.EndJob();
    if (ok) EndDoc(dc); else AbortDoc(dc);
  }
  DeleteDC(dc);
  return ok;
}

// ------------------------------------------------------------------ preview pane

struct PreviewState {
  PageSource* src = nullptr;
  int page = 0, count = 1;
  double zoom = 0;          // 0 = fit page, -1 = fit width, otherwise 1.0 = 100 %
  SIZE paper = {0, 0};      // paper size in twips (0 = page size)
  int scrollX = 0, scrollY = 0;
  HBITMAP cache = nullptr;
  int cachePage = -1, cacheW = 0, cacheH = 0;
  std::function<void()> changed;
};

const wchar_t* kPaneClass = L"QCSDPreviewPane";

SIZE PaperTw(PreviewState* st) {
  SIZE p = st->paper;
  if (p.cx <= 0 || p.cy <= 0) p = st->src->PageSizeTw();
  return p;
}

// Display size of the paper in pixels for the current zoom.
SIZE PaperPx(HWND h, PreviewState* st) {
  RECT rc;
  GetClientRect(h, &rc);
  SIZE tw = PaperTw(st);
  int dpi = Dpi(h);
  double pxPerTw = dpi / 1440.0;
  int m = MulDiv(16, dpi, 96);
  if (st->zoom == 0) pxPerTw = std::min((rc.right - 2.0 * m) / tw.cx, (rc.bottom - 2.0 * m) / tw.cy);
  else if (st->zoom < 0) pxPerTw = (rc.right - 2.0 * m - GetSystemMetrics(SM_CXVSCROLL)) / tw.cx;
  else pxPerTw *= st->zoom;
  pxPerTw = std::max(pxPerTw, 0.005);
  return {std::max(8, (int)(tw.cx * pxPerTw)), std::max(8, (int)(tw.cy * pxPerTw))};
}

void UpdateScrollBars(HWND h, PreviewState* st) {
  RECT rc;
  GetClientRect(h, &rc);
  SIZE p = PaperPx(h, st);
  int m = MulDiv(16, Dpi(h), 96);
  int cw = p.cx + 2 * m, ch = p.cy + 2 * m;
  st->scrollX = std::max(0, std::min(st->scrollX, cw - (int)rc.right));
  st->scrollY = std::max(0, std::min(st->scrollY, ch - (int)rc.bottom));
  SCROLLINFO si = {sizeof(si), SIF_ALL | SIF_DISABLENOSCROLL};
  si.nMin = 0;
  si.nMax = cw - 1;
  si.nPage = rc.right;
  si.nPos = st->scrollX;
  SetScrollInfo(h, SB_HORZ, &si, TRUE);
  si.nMax = ch - 1;
  si.nPage = rc.bottom;
  si.nPos = st->scrollY;
  SetScrollInfo(h, SB_VERT, &si, TRUE);
  ShowScrollBar(h, SB_HORZ, cw > rc.right);
  ShowScrollBar(h, SB_VERT, ch > rc.bottom);
}

void PaintPane(HWND h, HDC dc, PreviewState* st) {
  RECT rc;
  GetClientRect(h, &rc);
  FillSolid(dc, rc, IsDarkTheme() ? RGB(0x2B, 0x2B, 0x2B) : RGB(0xD8, 0xD8, 0xD8));
  if (!st || !st->src) return;
  SIZE p = PaperPx(h, st);
  int m = MulDiv(16, Dpi(h), 96);
  int x = std::max<int>(m, ((int)rc.right - (int)p.cx) / 2) - st->scrollX, y = std::max<int>(m, ((int)rc.bottom - (int)p.cy) / 2) - st->scrollY;
  RECT paper = {x, y, x + p.cx, y + p.cy};
  RECT shadow = paper;
  OffsetRect(&shadow, 3, 3);
  FillSolid(dc, shadow, RGB(0x90, 0x90, 0x90));
  FillSolid(dc, paper, RGB(255, 255, 255));
  // page fitted on the paper (keeps aspect ratio, centred) like the printed output
  SIZE pt = st->src->PageSizeTw(), ptw = PaperTw(st);
  double s = std::min((double)ptw.cx / pt.cx, (double)ptw.cy / pt.cy);
  int pw = (int)(p.cx * (pt.cx * s / ptw.cx)), ph = (int)(p.cy * (pt.cy * s / ptw.cy));
  RECT pageR = {x + (p.cx - pw) / 2, y + (p.cy - ph) / 2, 0, 0};
  pageR.right = pageR.left + pw;
  pageR.bottom = pageR.top + ph;
  if (!st->cache || st->cachePage != st->page || st->cacheW != pw || st->cacheH != ph) {
    if (st->cache) DeleteObject(st->cache);
    // render at 2x and let StretchBlt / HALFTONE smooth it for small sizes
    int k = pw < 1200 ? 2 : 1;
    HDC mdc = CreateCompatibleDC(dc);
    HBITMAP big = CreateCompatibleBitmap(dc, pw * k, ph * k);
    HGDIOBJ ob = SelectObject(mdc, big);
    RECT br = {0, 0, pw * k, ph * k};
    FillRect(mdc, &br, (HBRUSH)GetStockObject(WHITE_BRUSH));
    SaveDC(mdc);
    st->src->RenderPage(mdc, st->page, br);
    RestoreDC(mdc, -1);
    HDC cdc = CreateCompatibleDC(dc);
    st->cache = CreateCompatibleBitmap(dc, pw, ph);
    HGDIOBJ oc = SelectObject(cdc, st->cache);
    SetStretchBltMode(cdc, HALFTONE);
    SetBrushOrgEx(cdc, 0, 0, nullptr);
    StretchBlt(cdc, 0, 0, pw, ph, mdc, 0, 0, pw * k, ph * k, SRCCOPY);
    SelectObject(cdc, oc);
    DeleteDC(cdc);
    SelectObject(mdc, ob);
    DeleteObject(big);
    DeleteDC(mdc);
    st->cachePage = st->page;
    st->cacheW = pw;
    st->cacheH = ph;
  }
  HDC cdc = CreateCompatibleDC(dc);
  HGDIOBJ oc = SelectObject(cdc, st->cache);
  BitBlt(dc, pageR.left, pageR.top, pw, ph, cdc, 0, 0, SRCCOPY);
  SelectObject(cdc, oc);
  DeleteDC(cdc);
  FrameRect(dc, &paper, CachedBrush(RGB(0xA0, 0xA0, 0xA0)));
}

LRESULT CALLBACK PaneProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  PreviewState* st = (PreviewState*)GetWindowLongPtrW(h, GWLP_USERDATA);
  switch (m) {
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(h, &ps);
      RECT rc;
      GetClientRect(h, &rc);
      HDC mdc = CreateCompatibleDC(dc);
      HBITMAP bmp = CreateCompatibleBitmap(dc, std::max<LONG>(1, rc.right), std::max<LONG>(1, rc.bottom));
      HGDIOBJ ob = SelectObject(mdc, bmp);
      PaintPane(h, mdc, st);
      BitBlt(dc, 0, 0, rc.right, rc.bottom, mdc, 0, 0, SRCCOPY);
      SelectObject(mdc, ob);
      DeleteObject(bmp);
      DeleteDC(mdc);
      EndPaint(h, &ps);
      return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_SIZE: if (st) UpdateScrollBars(h, st); InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_HSCROLL: case WM_VSCROLL: {
      if (!st) break;
      int bar = m == WM_HSCROLL ? SB_HORZ : SB_VERT;
      SCROLLINFO si = {sizeof(si), SIF_ALL};
      GetScrollInfo(h, bar, &si);
      int pos = si.nPos, line = MulDiv(40, Dpi(h), 96);
      switch (LOWORD(w)) {
        case SB_LINEUP: pos -= line; break;
        case SB_LINEDOWN: pos += line; break;
        case SB_PAGEUP: pos -= (int)si.nPage; break;
        case SB_PAGEDOWN: pos += (int)si.nPage; break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: pos = si.nTrackPos; break;
        case SB_TOP: pos = 0; break;
        case SB_BOTTOM: pos = si.nMax; break;
      }
      (bar == SB_HORZ ? st->scrollX : st->scrollY) = pos;
      UpdateScrollBars(h, st);
      InvalidateRect(h, nullptr, FALSE);
      return 0;
    }
    case WM_MOUSEWHEEL: {
      if (!st) break;
      int d = GET_WHEEL_DELTA_WPARAM(w);
      if (GET_KEYSTATE_WPARAM(w) & MK_CONTROL) {
        double z = st->zoom > 0 ? st->zoom : (double)PaperPx(h, st).cx / (PaperTw(st).cx * Dpi(h) / 1440.0);
        z = d > 0 ? z * 1.25 : z / 1.25;
        st->zoom = std::max(0.1, std::min(5.0, z));
        if (st->changed) st->changed();
        UpdateScrollBars(h, st);
        InvalidateRect(h, nullptr, FALSE);
        return 0;
      }
      RECT rc;
      GetClientRect(h, &rc);
      SIZE p = PaperPx(h, st);
      if (p.cy + MulDiv(32, Dpi(h), 96) <= rc.bottom) {  // whole page visible: the wheel turns pages
        int np = st->page + (d < 0 ? 1 : -1);
        if (np >= 0 && np < st->count) { st->page = np; if (st->changed) st->changed(); InvalidateRect(h, nullptr, FALSE); }
        return 0;
      }
      st->scrollY -= d * MulDiv(60, Dpi(h), 96) / WHEEL_DELTA;
      UpdateScrollBars(h, st);
      InvalidateRect(h, nullptr, FALSE);
      return 0;
    }
    case WM_LBUTTONDOWN: SetFocus(h); return 0;
    case WM_DESTROY: if (st && st->cache) { DeleteObject(st->cache); st->cache = nullptr; } return 0;
  }
  return DefWindowProcW(h, m, w, l);
}

HWND CreatePane(Form& f, PreviewState* st, int x, int y, int w, int h) {
  static bool reg = false;
  if (!reg) {
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = PaneProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kPaneClass;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    RegisterClassW(&wc);
    reg = true;
  }
  HWND p = f.Add(kPaneClass, L"", WS_HSCROLL | WS_VSCROLL | WS_TABSTOP, x, y, w, h, 9000, WS_EX_CLIENTEDGE);
  SetWindowLongPtrW(p, GWLP_USERDATA, (LONG_PTR)st);
  UpdateScrollBars(p, st);
  return p;
}

void InvalidatePane(HWND pane, PreviewState* st) {
  if (st->cache) { DeleteObject(st->cache); st->cache = nullptr; }
  st->cachePage = -1;
  UpdateScrollBars(pane, st);
  InvalidateRect(pane, nullptr, FALSE);
}

SIZE PrinterPaperTw(const std::wstring& printer, const std::vector<uint8_t>& devmode, int orientation, SIZE page) {
  std::vector<uint8_t> dmb = devmode;
  DEVMODEW* dm = dmb.size() >= sizeof(DEVMODEW) ? (DEVMODEW*)dmb.data() : nullptr;
  if (dm) {
    dm->dmFields |= DM_ORIENTATION;
    bool land = orientation == 2 || (orientation == 0 && page.cx > page.cy);
    dm->dmOrientation = land ? DMORIENT_LANDSCAPE : DMORIENT_PORTRAIT;
  }
  HDC ic = CreateICW(L"WINSPOOL", printer.c_str(), nullptr, dm);
  SIZE r = {0, 0};
  if (ic) {
    int pw = GetDeviceCaps(ic, PHYSICALWIDTH), ph = GetDeviceCaps(ic, PHYSICALHEIGHT);
    int dx = GetDeviceCaps(ic, LOGPIXELSX), dy = GetDeviceCaps(ic, LOGPIXELSY);
    if (pw > 0 && ph > 0 && dx > 0 && dy > 0) r = {MulDiv(pw, 1440, dx), MulDiv(ph, 1440, dy)};
    DeleteDC(ic);
  }
  return r;
}

}  // namespace

// ------------------------------------------------------------------ print dialog

bool PrintDialogEx(HWND owner, PageSource& src, const std::wstring& title) {
  enum { ID_PRINTER = 600, ID_PROPS, ID_COPIES, ID_COPYSPIN, ID_COLLATE, ID_ALL, ID_CURRENT, ID_RANGE, ID_RANGETEXT, ID_ORIENT,
         ID_PREV, ID_NEXT, ID_PAGELBL, ID_STATUS };
  HDC screen = GetDC(nullptr);
  src.BeginJob(screen);
  PreviewState st;
  st.src = &src;
  st.count = std::max(1, src.PageCount());
  PrintSettings ps;
  std::vector<std::wstring> printers = Printers();
  std::wstring def = GetSettingStr(L"LastPrinter", DefaultPrinter());
  if (std::find(printers.begin(), printers.end(), def) == printers.end()) def = DefaultPrinter();
  int sel = 0;
  for (int i = 0; i < (int)printers.size(); i++) if (printers[i] == def) sel = i;
  if (printers.empty()) {
    src.EndJob();
    ReleaseDC(nullptr, screen);
    ErrorBox(owner, tr(L"No printer is installed.", L"没有安装打印机。"));
    return false;
  }
  ps.printer = printers[sel];
  ps.devmode = DevModeFor(owner, ps.printer, false, nullptr);
  ps.orientation = (int)GetSettingInt(L"PrintOrientation", 0);
  if (ps.orientation > 2) ps.orientation = 0;
  Form f(owner, tr(L"Print", L"打印"), 900, 600);
  int x = 16, y = 14, lw = 300;
  f.Label(tr(L"Printer:", L"打印机："), x, y, lw);
  f.Combo(x, y + 22, lw, ID_PRINTER, printers, sel);
  f.Button(tr(L"Printer &Properties...", L"打印机属性(&P)..."), x, y + 54, 160, 28, ID_PROPS);
  y += 100;
  f.Group(tr(L"Copies", L"份数"), x - 4, y, lw + 8, 84);
  f.Label(tr(L"Number of copies:", L"打印份数："), x + 8, y + 26, 140);
  f.Edit(L"1", x + 150, y + 22, 70, ID_COPIES, ES_NUMBER);
  HWND spin = f.Add(UPDOWN_CLASSW, L"", UDS_SETBUDDYINT | UDS_ALIGNRIGHT | UDS_ARROWKEYS, 0, 0, 0, 0, ID_COPYSPIN);
  SendMessageW(spin, UDM_SETBUDDY, (WPARAM)f.ctl[ID_COPIES], 0);
  SendMessageW(spin, UDM_SETRANGE32, 1, 999);
  f.Check(tr(L"Collate", L"逐份打印"), x + 8, y + 52, 200, ID_COLLATE, true);
  y += 96;
  f.Group(tr(L"Pages", L"页面范围"), x - 4, y, lw + 8, 120);
  f.Radio(tr(L"&All pages", L"全部(&A)"), x + 8, y + 22, 280, ID_ALL, true, true);
  f.Radio(tr(L"C&urrent page", L"当前页(&U)"), x + 8, y + 46, 280, ID_CURRENT, false);
  f.Radio(tr(L"Pa&ges:", L"页码(&G)："), x + 8, y + 70, 80, ID_RANGE, false);
  f.Edit(L"", x + 92, y + 70, 200, ID_RANGETEXT);
  f.Label(tr(L"e.g. 1-3, 5, 8-", L"例如 1-3, 5, 8-"), x + 92, y + 96, 200, 18);
  y += 132;
  f.Label(tr(L"Orientation:", L"方向："), x, y + 4, 100);
  f.Combo(x + 110, y, lw - 110, ID_ORIENT, {tr(L"Automatic (by page shape)", L"自动（按页面形状）"), tr(L"Portrait", L"纵向"), tr(L"Landscape", L"横向")}, ps.orientation);
  y += 40;
  f.Label(L"", x, y, lw, 40, ID_STATUS);
  f.Button(tr(L"&Print", L"打印(&P)"), x, 548, 140, 34, IDOK, true);
  f.Button(tr(L"Cancel", L"取消"), x + 160, 548, 140, 34, IDCANCEL);
  // preview
  HWND pane = CreatePane(f, &st, 336, 14, 548, 520);
  f.Button(L"\u25C0", 336, 548, 40, 30, ID_PREV);
  f.Label(L"", 384, 554, 200, 22, ID_PAGELBL);
  f.Button(L"\u25B6", 590, 548, 40, 30, ID_NEXT);
  auto refresh = [&]() {
    st.count = std::max(1, src.PageCount());
    st.page = std::max(0, std::min(st.page, st.count - 1));
    f.SetText(ID_PAGELBL, Fmt(tr(L"Page %d of %d", L"第 %d 页，共 %d 页"), st.page + 1, st.count));
    st.paper = PrinterPaperTw(ps.printer, ps.devmode, ps.orientation, src.PageSizeTw());
    SIZE p = st.paper.cx ? st.paper : src.PageSizeTw();
    f.SetText(ID_STATUS, Fmt(tr(L"Paper: %.0f \u00D7 %.0f mm", L"纸张：%.0f \u00D7 %.0f 毫米"), p.cx * 25.4 / 1440, p.cy * 25.4 / 1440));
    InvalidatePane(pane, &st);
  };
  st.changed = [&]() { f.SetText(ID_PAGELBL, Fmt(tr(L"Page %d of %d", L"第 %d 页，共 %d 页"), st.page + 1, st.count)); };
  refresh();
  bool doPrint = false;
  f.onCommand = [&](int id, int code) {
    switch (id) {
      case ID_PRINTER:
        if (code == CBN_SELCHANGE) {
          int i = f.Sel(ID_PRINTER);
          if (i >= 0) { ps.printer = printers[i]; ps.devmode = DevModeFor(f.hwnd, ps.printer, false, nullptr); refresh(); }
        }
        break;
      case ID_PROPS: {
        auto dm = DevModeFor(f.hwnd, ps.printer, true, &ps.devmode);
        if (!dm.empty()) {
          ps.devmode = dm;
          DEVMODEW* d = (DEVMODEW*)dm.data();
          if (d->dmFields & DM_ORIENTATION) {  // the driver dialog may change the orientation
            ps.orientation = d->dmOrientation == DMORIENT_LANDSCAPE ? 2 : 1;
            SendMessageW(f.ctl[ID_ORIENT], CB_SETCURSEL, ps.orientation, 0);
          }
          refresh();
        }
        break;
      }
      case ID_ORIENT: if (code == CBN_SELCHANGE) { ps.orientation = std::max(0, f.Sel(ID_ORIENT)); refresh(); } break;
      case ID_RANGETEXT: if (code == EN_CHANGE && !f.Checked(ID_RANGE)) { SendMessageW(f.ctl[ID_RANGE], BM_CLICK, 0, 0); SetFocus(f.ctl[ID_RANGETEXT]); } break;
      case ID_PREV: if (st.page > 0) { st.page--; refresh(); } break;
      case ID_NEXT: if (st.page + 1 < st.count) { st.page++; refresh(); } break;
      case IDOK: {
        ps.copies = std::max(1, std::min(999, _wtoi(f.Text(ID_COPIES).c_str())));
        ps.collate = f.Checked(ID_COLLATE);
        ps.pages.clear();
        if (f.Checked(ID_CURRENT)) ps.pages.push_back(st.page);
        else if (f.Checked(ID_RANGE) && !ParsePageRange(f.Text(ID_RANGETEXT), st.count, ps.pages)) {
          ErrorBox(f.hwnd, Fmt(tr(L"Enter page numbers between 1 and %d, for example 1-3, 5.", L"请输入 1 到 %d 之间的页码，例如 1-3, 5。"), st.count));
          SetFocus(f.ctl[ID_RANGETEXT]);
          break;
        }
        doPrint = true;
        f.End(IDOK);
        break;
      }
    }
  };
  f.onMessage = [&](MSG& msg) {
    if (msg.message == WM_KEYDOWN && (msg.hwnd == pane) && (msg.wParam == VK_NEXT || msg.wParam == VK_PRIOR)) {
      SendMessageW(f.hwnd, WM_COMMAND, msg.wParam == VK_NEXT ? ID_NEXT : ID_PREV, 0);
      return true;
    }
    return false;
  };
  f.Run(f.ctl[ID_PRINTER]);
  src.EndJob();
  ReleaseDC(nullptr, screen);
  if (!doPrint) return false;
  SetSettingStr(L"LastPrinter", ps.printer);
  SetSettingInt(L"PrintOrientation", (DWORD)ps.orientation);
  HCURSOR old = SetCursor(LoadCursor(nullptr, IDC_WAIT));
  bool ok = RunPrintJob(owner, src, title, ps);
  SetCursor(old);
  if (!ok) ErrorBox(owner, tr(L"Printing failed.", L"打印失败。"));
  return ok;
}

// ------------------------------------------------------------------ print preview window

void ShowPrintPreview(HWND owner, PageSource& src, const std::wstring& title) {
  enum { ID_PRINT = 700, ID_FIRST, ID_PREV, ID_NEXT, ID_LAST, ID_PAGE, ID_OF, ID_ZOOMOUT, ID_ZOOM, ID_ZOOMIN, ID_SETUP };
  HDC screen = GetDC(nullptr);
  src.BeginJob(screen);
  PreviewState st;
  st.src = &src;
  st.count = std::max(1, src.PageCount());
  Form f(owner, Fmt(tr(L"Print Preview - %s", L"打印预览 - %s"), title.c_str()), 980, 700, WS_THICKFRAME | WS_MAXIMIZEBOX | WS_MINIMIZEBOX);
  f.Button(tr(L"&Print...", L"打印(&P)..."), 10, 8, 96, 30, ID_PRINT);
  f.Button(L"\u23EE", 124, 8, 36, 30, ID_FIRST);
  f.Button(L"\u25C0", 162, 8, 36, 30, ID_PREV);
  f.Edit(L"1", 204, 11, 48, ID_PAGE, ES_NUMBER | ES_CENTER);
  f.Label(L"", 258, 15, 70, 22, ID_OF);
  f.Button(L"\u25B6", 330, 8, 36, 30, ID_NEXT);
  f.Button(L"\u23ED", 368, 8, 36, 30, ID_LAST);
  f.Button(L"\u2212", 424, 8, 36, 30, ID_ZOOMOUT);
  std::vector<std::wstring> zooms = {tr(L"Whole page", L"整页"), tr(L"Page width", L"页宽"), L"50%", L"75%", L"100%", L"150%", L"200%", L"300%"};
  f.Combo(464, 11, 130, ID_ZOOM, zooms, 0, true);
  f.Button(L"+", 598, 8, 36, 30, ID_ZOOMIN);
  f.Button(tr(L"Close", L"关闭"), 880, 8, 90, 30, IDCANCEL);
  HWND pane = CreatePane(f, &st, 0, 46, 980, 654);
  auto sync = [&]() {
    st.page = std::max(0, std::min(st.page, st.count - 1));
    f.SetText(ID_PAGE, Fmt(L"%d", st.page + 1));
    f.SetText(ID_OF, Fmt(tr(L"of %d", L"/ %d 页"), st.count));
    int zi = st.zoom == 0 ? 0 : st.zoom < 0 ? 1 : -1;
    double zs[] = {0.5, 0.75, 1.0, 1.5, 2.0, 3.0};
    for (int i = 0; i < 6; i++) if (std::fabs(st.zoom - zs[i]) < 1e-6) zi = 2 + i;
    if (zi >= 0) SendMessageW(f.ctl[ID_ZOOM], CB_SETCURSEL, zi, 0);
    else SetWindowTextW(f.ctl[ID_ZOOM], Fmt(L"%d%%", (int)std::lround(st.zoom * 100)).c_str());
    EnableWindow(f.ctl[ID_PREV], st.page > 0);
    EnableWindow(f.ctl[ID_FIRST], st.page > 0);
    EnableWindow(f.ctl[ID_NEXT], st.page + 1 < st.count);
    EnableWindow(f.ctl[ID_LAST], st.page + 1 < st.count);
  };
  st.changed = [&]() { sync(); };
  auto go = [&](int p) { st.page = p; sync(); InvalidatePane(pane, &st); };
  auto zoomStep = [&](bool in) {
    double cur = st.zoom > 0 ? st.zoom : (double)PaperPx(pane, &st).cx / (PaperTw(&st).cx * Dpi(pane) / 1440.0);
    static const double steps[] = {0.1, 0.25, 0.5, 0.75, 1.0, 1.5, 2.0, 3.0, 4.0, 5.0};
    const int nSteps = (int)(sizeof(steps) / sizeof(steps[0]));
    double next = cur;
    if (in) { for (double s : steps) if (s > cur + 1e-3) { next = s; break; } }
    else { for (int i = nSteps - 1; i >= 0; i--) if (steps[i] < cur - 1e-3) { next = steps[i]; break; } }
    st.zoom = next;
    sync();
    InvalidatePane(pane, &st);
  };
  f.onProc = [&](UINT m, WPARAM, LPARAM l, bool* handled) -> LRESULT {
    if (m == WM_SIZE) {
      int W = LOWORD(l), H = HIWORD(l);
      SetWindowPos(pane, nullptr, 0, f.S(46), W, std::max(10, H - f.S(46)), SWP_NOZORDER);
      SetWindowPos(f.ctl[IDCANCEL], nullptr, W - f.S(100), f.S(8), 0, 0, SWP_NOZORDER | SWP_NOSIZE);
      InvalidatePane(pane, &st);
      *handled = true;
    }
    if (m == WM_GETMINMAXINFO) { ((MINMAXINFO*)l)->ptMinTrackSize = {f.S(700), f.S(400)}; *handled = true; }
    return 0;
  };
  bool printNow = false;
  f.onCommand = [&](int id, int code) {
    switch (id) {
      case ID_PRINT: printNow = true; f.End(IDOK); break;
      case ID_FIRST: go(0); break;
      case ID_PREV: go(st.page - 1); break;
      case ID_NEXT: go(st.page + 1); break;
      case ID_LAST: go(st.count - 1); break;
      case ID_ZOOMIN: zoomStep(true); break;
      case ID_ZOOMOUT: zoomStep(false); break;
      case ID_ZOOM:
        if (code == CBN_SELCHANGE) {
          int i = f.Sel(ID_ZOOM);
          double zs[] = {0, -1, 0.5, 0.75, 1.0, 1.5, 2.0, 3.0};
          if (i >= 0 && i < 8) { st.zoom = zs[i]; st.scrollX = st.scrollY = 0; sync(); InvalidatePane(pane, &st); }
        }
        break;
      case IDOK:  // Enter in the page box or in the zoom box ("120%")
        if (GetFocus() == f.ctl[ID_PAGE]) go(_wtoi(f.Text(ID_PAGE).c_str()) - 1);
        else if (IsChild(f.ctl[ID_ZOOM], GetFocus())) {
          int z = _wtoi(f.Text(ID_ZOOM).c_str());
          if (z >= 10 && z <= 500) { st.zoom = z / 100.0; sync(); InvalidatePane(pane, &st); }
        }
        break;
    }
  };
  f.onMessage = [&](MSG& msg) {
    if (msg.message != WM_KEYDOWN) return false;
    if (msg.hwnd == f.ctl[ID_PAGE] && msg.wParam == VK_RETURN) { go(_wtoi(f.Text(ID_PAGE).c_str()) - 1); return true; }
    if (msg.hwnd == f.ctl[ID_PAGE]) return false;
    bool ctrl = GetKeyState(VK_CONTROL) < 0;
    switch (msg.wParam) {
      case VK_NEXT: case VK_RIGHT: if (!ctrl) { go(st.page + 1); return true; } break;
      case VK_PRIOR: case VK_LEFT: if (!ctrl) { go(st.page - 1); return true; } break;
      case VK_HOME: go(0); return true;
      case VK_END: go(st.count - 1); return true;
      case VK_ADD: case VK_OEM_PLUS: if (ctrl) { zoomStep(true); return true; } break;
      case VK_SUBTRACT: case VK_OEM_MINUS: if (ctrl) { zoomStep(false); return true; } break;
      case 'P': if (ctrl) { printNow = true; f.End(IDOK); return true; } break;
    }
    return false;
  };
  sync();
  ShowWindow(f.hwnd, SW_SHOWMAXIMIZED);
  f.Run(pane);
  src.EndJob();
  ReleaseDC(nullptr, screen);
  if (printNow) PrintDialogEx(owner, src, title);
}

// ------------------------------------------------------------------ page setup

bool PageSetupDialog(HWND owner, PageSetupInfo& io) {
  enum { ID_PAPER = 800, ID_W, ID_H, ID_PORT, ID_LAND, ID_ML, ID_MR, ID_MT, ID_MB, ID_PRESET, ID_SAMPLE };
  struct Paper { const wchar_t* en; const wchar_t* zh; int w, h; };
  const Paper papers[] = {{L"A4 (210 \u00D7 297 mm)", L"A4 (210 \u00D7 297 毫米)", 11906, 16838}, {L"Letter (8.5 \u00D7 11 in)", L"Letter (8.5 \u00D7 11 英寸)", 12240, 15840},
                          {L"Legal (8.5 \u00D7 14 in)", L"Legal (8.5 \u00D7 14 英寸)", 12240, 20160}, {L"A3 (297 \u00D7 420 mm)", L"A3 (297 \u00D7 420 毫米)", 16838, 23811},
                          {L"A5 (148 \u00D7 210 mm)", L"A5 (148 \u00D7 210 毫米)", 8391, 11906}, {L"B5 (182 \u00D7 257 mm)", L"B5 (182 \u00D7 257 毫米)", 10319, 14571},
                          {L"Custom", L"自定义", 0, 0}};
  const int nPapers = 7;
  PageSetupInfo ps = io;
  bool land = ps.pageW > ps.pageH;
  auto mm = [](int tw) { return Fmt(L"%.1f", tw * 25.4 / 1440.0); };
  auto tw = [](const std::wstring& s) { return (int)std::lround(_wtof(s.c_str()) * 1440.0 / 25.4); };
  int pw = std::min(ps.pageW, ps.pageH), ph = std::max(ps.pageW, ps.pageH);
  int psel = nPapers - 1;
  for (int i = 0; i < nPapers - 1; i++) if (std::abs(papers[i].w - pw) < 30 && std::abs(papers[i].h - ph) < 30) psel = i;
  std::vector<std::wstring> names;
  for (auto& p : papers) names.push_back(tr(p.en, p.zh));
  Form f(owner, tr(L"Page Setup", L"页面设置"), 560, 400);
  f.Group(tr(L"Paper", L"纸张"), 12, 10, 340, 128);
  f.Combo(26, 34, 310, ID_PAPER, names, psel);
  f.Label(tr(L"Width (mm):", L"宽度（毫米）："), 26, 74, 110);
  f.Edit(mm(ps.pageW), 140, 70, 70, ID_W);
  f.Label(tr(L"Height (mm):", L"高度（毫米）："), 26, 106, 110);
  f.Edit(mm(ps.pageH), 140, 102, 70, ID_H);
  f.Group(tr(L"Orientation", L"方向"), 12, 146, 340, 60);
  f.Radio(tr(L"&Portrait", L"纵向(&P)"), 26, 170, 140, ID_PORT, !land, true);
  f.Radio(tr(L"&Landscape", L"横向(&L)"), 180, 170, 140, ID_LAND, land);
  f.Group(tr(L"Margins (mm)", L"页边距（毫米）"), 12, 214, 340, 132);
  f.Label(tr(L"Top:", L"上："), 26, 242, 60);
  f.Edit(mm(ps.marT), 90, 238, 70, ID_MT);
  f.Label(tr(L"Bottom:", L"下："), 180, 242, 60);
  f.Edit(mm(ps.marB), 250, 238, 70, ID_MB);
  f.Label(tr(L"Left:", L"左："), 26, 278, 60);
  f.Edit(mm(ps.marL), 90, 274, 70, ID_ML);
  f.Label(tr(L"Right:", L"右："), 180, 278, 60);
  f.Edit(mm(ps.marR), 250, 274, 70, ID_MR);
  f.Combo(26, 310, 294, ID_PRESET, {tr(L"Margin presets...", L"页边距预设..."), tr(L"Normal (25.4 mm)", L"普通（25.4 毫米）"), tr(L"Narrow (12.7 mm)", L"窄（12.7 毫米）"),
                                     tr(L"Moderate (25.4 / 19.1 mm)", L"适中（25.4 / 19.1 毫米）"), tr(L"Wide (25.4 / 50.8 mm)", L"宽（25.4 / 50.8 毫米）")}, 0);
  HWND sample = f.Add(L"STATIC", L"", SS_OWNERDRAW, 368, 18, 176, 290, ID_SAMPLE);
  f.Button(tr(L"OK", L"确定"), 340, 358, 100, 30, IDOK, true);
  f.Button(tr(L"Cancel", L"取消"), 448, 358, 100, 30, IDCANCEL);
  bool updating = false;
  auto read = [&]() {
    PageSetupInfo r = ps;
    r.pageW = tw(f.Text(ID_W));
    r.pageH = tw(f.Text(ID_H));
    r.marT = tw(f.Text(ID_MT));
    r.marB = tw(f.Text(ID_MB));
    r.marL = tw(f.Text(ID_ML));
    r.marR = tw(f.Text(ID_MR));
    return r;
  };
  auto setSize = [&](int w, int h) {
    updating = true;
    bool l = f.Checked(ID_LAND);
    f.SetText(ID_W, mm(l ? std::max(w, h) : std::min(w, h)));
    f.SetText(ID_H, mm(l ? std::min(w, h) : std::max(w, h)));
    updating = false;
    InvalidateRect(sample, nullptr, TRUE);
  };
  f.onProc = [&](UINT m, WPARAM, LPARAM l, bool* handled) -> LRESULT {
    if (m == WM_DRAWITEM && ((DRAWITEMSTRUCT*)l)->CtlID == ID_SAMPLE) {
      DRAWITEMSTRUCT* di = (DRAWITEMSTRUCT*)l;
      PageSetupInfo r = read();
      RECT rc = di->rcItem;
      FillRect(di->hDC, &rc, GetSysColorBrush(COLOR_BTNFACE));
      if (r.pageW > 0 && r.pageH > 0) {
        double s = std::min((rc.right - 20.0) / r.pageW, (rc.bottom - 20.0) / r.pageH);
        int w = (int)(r.pageW * s), h = (int)(r.pageH * s);
        RECT pg = {(rc.right - w) / 2, (rc.bottom - h) / 2, (rc.right - w) / 2 + w, (rc.bottom - h) / 2 + h};
        RECT sh = pg;
        OffsetRect(&sh, 3, 3);
        FillSolid(di->hDC, sh, RGB(0x90, 0x90, 0x90));
        FillSolid(di->hDC, pg, RGB(255, 255, 255));
        FrameRect(di->hDC, &pg, CachedBrush(RGB(0x80, 0x80, 0x80)));
        RECT tx = {pg.left + (int)(r.marL * s), pg.top + (int)(r.marT * s), pg.right - (int)(r.marR * s), pg.bottom - (int)(r.marB * s)};
        for (int y = tx.top; y + 2 < tx.bottom; y += 5) { RECT ln = {tx.left, y, tx.right, y + 2}; if (ln.right > ln.left) FillSolid(di->hDC, ln, RGB(0xB8, 0xC8, 0xDC)); }
      }
      *handled = true;
      return TRUE;
    }
    return 0;
  };
  bool ok = false;
  f.onCommand = [&](int id, int code) {
    if (id == ID_PAPER && code == CBN_SELCHANGE) {
      int i = f.Sel(ID_PAPER);
      if (i >= 0 && i < nPapers - 1) setSize(papers[i].w, papers[i].h);
    }
    if ((id == ID_PORT || id == ID_LAND) && code == BN_CLICKED) {
      PageSetupInfo r = read();
      setSize(r.pageW, r.pageH);
    }
    if ((id == ID_W || id == ID_H) && code == EN_CHANGE && !updating) {
      SendMessageW(f.ctl[ID_PAPER], CB_SETCURSEL, nPapers - 1, 0);
      InvalidateRect(sample, nullptr, TRUE);
    }
    if ((id >= ID_ML && id <= ID_MB) && code == EN_CHANGE) InvalidateRect(sample, nullptr, TRUE);
    if (id == ID_PRESET && code == CBN_SELCHANGE) {
      int i = f.Sel(ID_PRESET);
      int t = 1440, s = 1440;
      if (i == 2) t = s = 720;
      else if (i == 3) { t = 1440; s = 1080; }
      else if (i == 4) { t = 1440; s = 2880; }
      if (i >= 1) {
        f.SetText(ID_MT, mm(t)); f.SetText(ID_MB, mm(t)); f.SetText(ID_ML, mm(s)); f.SetText(ID_MR, mm(s));
        SendMessageW(f.ctl[ID_PRESET], CB_SETCURSEL, 0, 0);
      }
    }
    if (id == IDOK) {
      PageSetupInfo r = read();
      if (r.pageW < 1440 || r.pageH < 1440 || r.pageW > 31680 || r.pageH > 31680) { ErrorBox(f.hwnd, tr(L"The paper size must be between 25.4 and 558.8 mm.", L"纸张尺寸必须在 25.4 到 558.8 毫米之间。")); return; }
      if (r.marL < 0 || r.marR < 0 || r.marT < 0 || r.marB < 0 || r.marL + r.marR > r.pageW - 720 || r.marT + r.marB > r.pageH - 720) {
        ErrorBox(f.hwnd, tr(L"The margins are too large for the paper size.", L"页边距相对于纸张尺寸过大。"));
        return;
      }
      ps = r;
      ok = true;
      f.End(IDOK);
    }
  };
  f.Run(f.ctl[ID_PAPER]);
  if (ok) io = ps;
  return ok;
}

}  // namespace qcsd
