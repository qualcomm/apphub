// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// QCOM-SmartDesk entry point: start page, command line and headless conversion.
#include "../common/app.h"
#include "../common/gfx.h"
#include "../common/frame.h"
#include "../common/theme.h"
#include "../common/services.h"
#include <map>
#include <commctrl.h>
#include <shellapi.h>
#include <objbase.h>
#include <windowsx.h>
#include <cstdio>
#include <io.h>
#include <crtdbg.h>
#include <fcntl.h>

#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace qcsd {

namespace {

HWND g_home = nullptr;
HWND g_recent = nullptr;
std::vector<std::wstring> g_recentPaths;
int g_hot = -1;       // 0..3 tiles, 100+ sidebar items
int g_listHot = -1;   // hovered recent row

enum { NAV_CMD = 0, NAV_LANG = 1, NAV_THEME = 2 };
struct Tile { int cmd; const wchar_t* glyph; const wchar_t* en; const wchar_t* zh; const wchar_t* subEn; const wchar_t* subZh; int kind; RECT rc; };
Tile g_tiles[] = {
    {CMD_NEW_DOC, L"\uE8A5", L"Blank Document", L"空白文字文档", L"Writer", L"文字", 1, {}},
    {CMD_NEW_SHEET, L"\uE80A", L"Blank Spreadsheet", L"空白表格", L"Sheet", L"表格", 2, {}},
    {CMD_NEW_SLIDES, L"\uE7F4", L"Blank Presentation", L"空白演示文稿", L"Slides", L"演示", 3, {}},
    {CMD_OPEN_PDF, L"\uEA90", L"Open PDF", L"打开 PDF", L"View & edit", L"查看和编辑", 4, {}},
};
struct Nav { int cmd; int type; const wchar_t* glyph; const wchar_t* en; const wchar_t* zh; bool bottom; RECT rc; };
Nav g_nav[] = {
    {0, NAV_CMD, L"\uE80F", L"Home", L"首页", false, {}},
    {CMD_NEW_DOC, NAV_CMD, L"\uE710", L"New", L"新建", false, {}},
    {CMD_OPEN, NAV_CMD, L"\uE8E5", L"Open", L"打开", false, {}},
    {CMD_NEW_TEMPLATE, NAV_CMD, L"\uE8F1", L"Templates", L"模板", false, {}},
    {0, NAV_LANG, L"\uE774", L"Language", L"语言", true, {}},
    {0, NAV_THEME, L"\uE790", L"Theme", L"主题", true, {}},
    {CMD_OPTIONS, NAV_CMD, L"\uE713", L"Options", L"选项", true, {}},
    {CMD_ABOUT, NAV_CMD, L"\uE946", L"About", L"关于", true, {}},
};
const int kNav = (int)(sizeof(g_nav) / sizeof(g_nav[0]));

int KindOfExt(const std::wstring& p) {
  std::wstring e = FileExt(p);
  for (auto x : {L"xlsx", L"xlsm", L"xltx", L"xls", L"csv", L"tsv", L"et"}) if (e == x) return 2;
  for (auto x : {L"pptx", L"pptm", L"potx", L"ppsx", L"ppt", L"dps"}) if (e == x) return 3;
  if (e == L"pdf") return 4;
  return 1;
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

int SideW(HWND h) { return Sc(h, 220); }

void FillRecent() {
  if (!g_recent) return;
  SendMessageW(g_recent, LB_RESETCONTENT, 0, 0);
  g_recentPaths.clear();
  for (auto& p : GetRecent()) {
    if (GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
    g_recentPaths.push_back(p);
    SendMessageW(g_recent, LB_ADDSTRING, 0, (LPARAM)FileName(p).c_str());
  }
  ShowWindow(g_recent, g_recentPaths.empty() ? SW_HIDE : SW_SHOW);
  if (g_home) InvalidateRect(g_home, nullptr, FALSE);
}

int TilesTop(HWND h) { return Sc(h, 132); }
int RecentTop(HWND h) { return TilesTop(h) + Sc(h, 150) + Sc(h, 46); }

void LayoutHome(HWND h) {
  RECT rc;
  GetClientRect(h, &rc);
  int sw = SideW(h);
  int x = sw + Sc(h, 40), y = TilesTop(h), th = Sc(h, 150), gap = Sc(h, 16);
  // tiles shrink (178 -> 120 DIPs) with the window instead of running off the right edge
  int tw = std::max(Sc(h, 120), std::min(Sc(h, 178), (int)(rc.right - x - Sc(h, 40) - 3 * gap) / 4));
  for (int i = 0; i < 4; i++) g_tiles[i].rc = {x + i * (tw + gap), y, x + i * (tw + gap) + tw, y + th};
  int ny = Sc(h, 92);
  for (int i = 0; i < kNav; i++)
    if (!g_nav[i].bottom) { g_nav[i].rc = {Sc(h, 10), ny, sw - Sc(h, 10), ny + Sc(h, 40)}; ny += Sc(h, 44); }
  int by = std::max<int>(rc.bottom - Sc(h, 16), ny + Sc(h, 44) * 4);  // bottom items never overlap the top ones
  for (int i = kNav - 1; i >= 0; i--)
    if (g_nav[i].bottom) { g_nav[i].rc = {Sc(h, 10), by - Sc(h, 40), sw - Sc(h, 10), by}; by -= Sc(h, 44); }
  int ry = RecentTop(h) + Sc(h, 30);
  SetWindowPos(g_recent, nullptr, x, ry, std::max<int>(Sc(h, 200), (int)rc.right - Sc(h, 40) - x), std::max<int>(Sc(h, 60), rc.bottom - ry - Sc(h, 40)), SWP_NOZORDER);
  SendMessageW(g_recent, LB_SETITEMHEIGHT, 0, Sc(h, 48));
  InvalidateRect(h, nullptr, FALSE);
}

void PaintHome(HWND h, HDC dc) {
  const Palette& p = Pal();
  bool dark = IsDarkTheme();
  RECT rc;
  GetClientRect(h, &rc);
  int sw = SideW(h);
  FillSolid(dc, rc, p.ribbon);
  RECT side = {0, 0, sw, rc.bottom};
  COLORREF sideBg = dark ? RGB(32, 32, 32) : RGB(232, 236, 244);
  FillSolid(dc, side, sideBg);
  SetBkMode(dc, TRANSPARENT);
  int dpi = Dpi(h);
  HFONT big = UiFont(dpi, 20, true), title = UiFont(dpi, 12, true), mid = UiFont(dpi, 11, true), body = UiFont(dpi, 10), smallF = UiFont(dpi, 9);
  HFONT icon = CreateFontW(-MulDiv(28, dpi, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, IconFontName());
  HFONT icon12 = CreateFontW(-MulDiv(12, dpi, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, IconFontName());
  // logo
  int is = Sc(h, 32);
  HICON app = KindIcon(0, is);
  if (app) DrawIconEx(dc, Sc(h, 22), Sc(h, 26), app, is, is, 0, nullptr, DI_NORMAL);
  HGDIOBJ of = SelectObject(dc, title);
  SetTextColor(dc, p.text);
  RECT lt = {Sc(h, 62), Sc(h, 22), sw, Sc(h, 62)};  // 12 pt: the full name fits the sidebar in both UI fonts
  DrawTextW(dc, L"QCOM-SmartDesk", -1, &lt, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
  // sidebar items
  for (int i = 0; i < kNav; i++) {
    Nav& n = g_nav[i];
    bool sel = i == 0, hot = g_hot == 100 + i;
    if (sel || hot) FillRound(dc, n.rc, Sc(h, 8), sel ? (dark ? RGB(52, 52, 56) : RGB(255, 255, 255)) : p.hover, sel ? (dark ? RGB(52, 52, 56) : RGB(255, 255, 255)) : p.hover);
    if (sel) {
      RECT bar = {n.rc.left + Sc(h, 2), n.rc.top + Sc(h, 11), n.rc.left + Sc(h, 5), n.rc.bottom - Sc(h, 11)};
      FillRound(dc, bar, Sc(h, 3), AccentColor(0), AccentColor(0));
    }
    SelectObject(dc, icon12);
    SetTextColor(dc, p.text);
    RECT g = {n.rc.left + Sc(h, 14), n.rc.top, n.rc.left + Sc(h, 40), n.rc.bottom};
    DrawTextW(dc, n.glyph, -1, &g, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, body);
    RECT t = {n.rc.left + Sc(h, 48), n.rc.top, n.rc.right, n.rc.bottom};
    DrawTextW(dc, tr(n.en, n.zh), -1, &t, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    if (n.type != NAV_CMD) {
      SelectObject(dc, smallF);
      SetTextColor(dc, p.textDim);
      RECT v = {n.rc.left, n.rc.top, n.rc.right - Sc(h, 12), n.rc.bottom};
      const wchar_t* val = n.type == NAV_LANG ? (GetLanguageSetting() == 0 ? tr(L"Windows", L"跟随系统") : GetLanguageSetting() == 1 ? L"中文" : L"English")
                                              : (GetThemeMode() == ThemeMode::System ? tr(L"Windows", L"跟随系统") : GetThemeMode() == ThemeMode::Dark ? tr(L"Dark", L"深色") : tr(L"Light", L"浅色"));
      DrawTextW(dc, val, -1, &v, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    }
  }
  // heading
  int x = sw + Sc(h, 40);
  SYSTEMTIME st;
  GetLocalTime(&st);
  const wchar_t* greet = st.wHour < 12 ? tr(L"Good morning", L"上午好") : st.wHour < 18 ? tr(L"Good afternoon", L"下午好") : tr(L"Good evening", L"晚上好");
  SelectObject(dc, big);
  SetTextColor(dc, p.text);
  RECT t1 = {x, Sc(h, 26), rc.right, Sc(h, 66)};
  DrawTextW(dc, greet, -1, &t1, DT_LEFT | DT_SINGLELINE);
  SelectObject(dc, body);
  SetTextColor(dc, p.textDim);
  RECT t2 = {x, Sc(h, 66), rc.right, Sc(h, 90)};
  DrawTextW(dc, tr(L"Writer \u00B7 Sheet \u00B7 Slides \u00B7 PDF  \u2014  compatible with DOCX, XLSX and PPTX files",
                   L"文字 \u00B7 表格 \u00B7 演示 \u00B7 PDF  \u2014  兼容 DOCX、XLSX 和 PPTX 文件"), -1, &t2, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
  SelectObject(dc, mid);
  SetTextColor(dc, p.text);
  RECT t3 = {x, TilesTop(h) - Sc(h, 30), rc.right, TilesTop(h) - Sc(h, 6)};
  DrawTextW(dc, tr(L"New", L"新建"), -1, &t3, DT_LEFT | DT_SINGLELINE | DT_BOTTOM);
  // tiles
  for (int i = 0; i < 4; i++) {
    Tile& tl = g_tiles[i];
    bool hot = i == g_hot;
    COLORREF accent = AccentColor(tl.kind);
    COLORREF card = p.panel;
    FillRound(dc, tl.rc, Sc(h, 12), card, hot ? accent : p.panelBorder);
    if (hot) { RECT in = tl.rc; InflateRect(&in, -1, -1); FrameRect(dc, &in, CachedBrush(accent)); }
    RECT band = {tl.rc.left + Sc(h, 8), tl.rc.top + Sc(h, 8), tl.rc.right - Sc(h, 8), tl.rc.top + Sc(h, 92)};
    COLORREF bandC = dark ? Blend(accent, RGB(0, 0, 0), 45) : Blend(accent, RGB(255, 255, 255), 86);
    FillRound(dc, band, Sc(h, 8), bandC, bandC);
    SelectObject(dc, icon);
    SetTextColor(dc, accent);
    DrawTextW(dc, tl.glyph, -1, &band, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, mid);
    SetTextColor(dc, p.text);
    RECT lr = {tl.rc.left + Sc(h, 12), tl.rc.top + Sc(h, 98), tl.rc.right - Sc(h, 8), tl.rc.top + Sc(h, 122)};
    DrawTextW(dc, tr(tl.en, tl.zh), -1, &lr, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    SelectObject(dc, smallF);
    SetTextColor(dc, p.textDim);
    RECT sr = {tl.rc.left + Sc(h, 12), tl.rc.top + Sc(h, 120), tl.rc.right - Sc(h, 8), tl.rc.bottom - Sc(h, 6)};
    DrawTextW(dc, tr(tl.subEn, tl.subZh), -1, &sr, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
  }
  // recent
  SelectObject(dc, mid);
  SetTextColor(dc, p.text);
  RECT t4 = {x, RecentTop(h), rc.right, RecentTop(h) + Sc(h, 26)};
  DrawTextW(dc, tr(L"Recent", L"最近使用"), -1, &t4, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
  if (g_recentPaths.empty()) {
    SelectObject(dc, body);
    SetTextColor(dc, p.textDim);
    RECT e = {x, RecentTop(h) + Sc(h, 34), rc.right - Sc(h, 20), RecentTop(h) + Sc(h, 80)};
    DrawTextW(dc, tr(L"Files you open appear here. Drop files on this window to open them.", L"打开过的文件会显示在这里。也可以把文件拖放到此窗口中打开。"), -1, &e,
              DT_LEFT | DT_WORDBREAK);
  }
  SelectObject(dc, smallF);
  SetTextColor(dc, p.textDim);
  RECT fr = {x, rc.bottom - Sc(h, 30), rc.right - Sc(h, 20), rc.bottom - Sc(h, 8)};
  DrawTextW(dc, Fmt(L"QCOM-SmartDesk %s   \u00A9 2026 Qualcomm Innovation Center, Inc.   BSD-3-Clause", QCOM_SMARTDESK_VERSION_W).c_str(), -1, &fr, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
  SelectObject(dc, of);
  for (HFONT f : {big, title, mid, body, smallF, icon, icon12}) DeleteObject(f);
}

void DrawRecentItem(DRAWITEMSTRUCT* di) {
  if (di->itemID == (UINT)-1 || di->itemID >= g_recentPaths.size()) return;
  HWND h = di->hwndItem;
  HDC dc = di->hDC;
  const Palette& p = Pal();
  RECT r = di->rcItem;
  bool sel = (di->itemState & ODS_SELECTED) != 0, hot = (int)di->itemID == g_listHot;
  FillSolid(dc, r, p.panel);
  if (sel || hot) {
    RECT b = r;
    InflateRect(&b, -Sc(h, 4), -Sc(h, 2));
    COLORREF c = sel ? p.checked : p.hover;
    FillRound(dc, b, Sc(h, 8), c, c);
  }
  const std::wstring& path = g_recentPaths[di->itemID];
  int is = Sc(h, 28);
  int cy = (r.top + r.bottom) / 2;
  HICON ic = KindIcon(KindOfExt(path), is);
  if (ic) DrawIconEx(dc, r.left + Sc(h, 16), cy - is / 2, ic, is, is, 0, nullptr, DI_NORMAL);
  SetBkMode(dc, TRANSPARENT);
  int dpi = Dpi(h);
  HFONT nf = UiFont(dpi, 10, true), sf = UiFont(dpi, 9);
  HGDIOBJ of = SelectObject(dc, nf);
  // modified time
  std::wstring when;
  WIN32_FILE_ATTRIBUTE_DATA fa;
  if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa)) {
    FILETIME lft;
    SYSTEMTIME st;
    FileTimeToLocalFileTime(&fa.ftLastWriteTime, &lft);
    FileTimeToSystemTime(&lft, &st);
    when = Fmt(L"%04d-%02d-%02d %02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
  }
  int dateW = Sc(h, 140);
  SetTextColor(dc, p.text);
  RECT nr = {r.left + Sc(h, 56), r.top + Sc(h, 5), r.right - dateW, cy + Sc(h, 1)};
  DrawTextW(dc, FileName(path).c_str(), -1, &nr, DT_LEFT | DT_BOTTOM | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
  SelectObject(dc, sf);
  SetTextColor(dc, p.textDim);
  std::wstring dir = path.substr(0, path.find_last_of(L"\\/") == std::wstring::npos ? 0 : path.find_last_of(L"\\/"));
  RECT pr = {r.left + Sc(h, 56), cy + Sc(h, 2), r.right - dateW, r.bottom - Sc(h, 4)};
  DrawTextW(dc, dir.c_str(), -1, &pr, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_PATH_ELLIPSIS | DT_NOPREFIX);
  RECT dr = {r.right - dateW, r.top, r.right - Sc(h, 16), r.bottom};
  DrawTextW(dc, when.c_str(), -1, &dr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
  SelectObject(dc, of);
  DeleteObject(nf);
  DeleteObject(sf);
}

void OpenRecent(int i) {
  if (i >= 0 && i < (int)g_recentPaths.size()) {
    std::wstring p = g_recentPaths[i];
    OpenAny(p, g_home);
  }
}

LRESULT CALLBACK RecentSub(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
  switch (m) {
    case WM_MOUSEMOVE: {
      DWORD r = (DWORD)SendMessageW(h, LB_ITEMFROMPOINT, 0, l);
      int i = HIWORD(r) ? -1 : (int)LOWORD(r);
      if (i != g_listHot) { g_listHot = i; InvalidateRect(h, nullptr, FALSE); }
      TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, h, 0};
      TrackMouseEvent(&tme);
      SetCursor(LoadCursor(nullptr, i >= 0 ? IDC_HAND : IDC_ARROW));
      break;
    }
    case WM_MOUSELEAVE: g_listHot = -1; InvalidateRect(h, nullptr, FALSE); break;
    case WM_LBUTTONUP: {
      DWORD r = (DWORD)SendMessageW(h, LB_ITEMFROMPOINT, 0, l);
      if (!HIWORD(r)) { LRESULT res = DefSubclassProc(h, m, w, l); OpenRecent(LOWORD(r)); return res; }
      break;
    }
    case WM_KEYDOWN:
      if (w == VK_RETURN) { OpenRecent((int)SendMessageW(h, LB_GETCURSEL, 0, 0)); return 0; }
      break;
    case WM_RBUTTONUP: {
      DWORD r = (DWORD)SendMessageW(h, LB_ITEMFROMPOINT, 0, l);
      if (HIWORD(r)) break;
      int i = LOWORD(r);
      SendMessageW(h, LB_SETCURSEL, i, 0);
      HMENU pm = CreatePopupMenu();
      AppendMenuStr(pm, 1, tr(L"&Open", L"打开(&O)"));
      AppendMenuStr(pm, 2, tr(L"Open File &Location", L"打开文件所在位置(&L)"));
      AppendMenuW(pm, MF_SEPARATOR, 0, nullptr);
      AppendMenuStr(pm, 3, tr(L"&Remove from List", L"从列表中删除(&R)"));
      POINT pt = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
      ClientToScreen(h, &pt);
      int c = (int)TrackPopupMenu(pm, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, GetParent(h), nullptr);
      DestroyMenu(pm);
      if (i >= (int)g_recentPaths.size()) return 0;
      std::wstring path = g_recentPaths[i];
      if (c == 1) OpenRecent(i);
      else if (c == 2) {
        std::wstring args = L"/select,\"" + path + L"\"";
        ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
      } else if (c == 3) { RemoveRecent(path); FillRecent(); }
      return 0;
    }
  }
  return DefSubclassProc(h, m, w, l);
}

void SettingMenu(HWND h, int type, const RECT& rc) {
  HMENU pm = CreatePopupMenu();
  if (type == NAV_LANG) {
    AppendMenuStr(pm, CMD_LANG_SYSTEM, tr(L"Follow &Windows", L"跟随 Windows(&W)"));
    AppendMenuStr(pm, CMD_LANG_ZH, L"中文 (&C)");
    AppendMenuStr(pm, CMD_LANG_EN, L"English (&E)");
    CheckMenuRadioItem(pm, CMD_LANG_SYSTEM, CMD_LANG_EN, CMD_LANG_SYSTEM + GetLanguageSetting(), MF_BYCOMMAND);
  } else {
    AppendMenuStr(pm, CMD_THEME_SYSTEM, tr(L"Follow &Windows", L"跟随 Windows(&W)"));
    AppendMenuStr(pm, CMD_THEME_LIGHT, tr(L"&Light", L"浅色(&L)"));
    AppendMenuStr(pm, CMD_THEME_DARK, tr(L"&Dark", L"深色(&D)"));
    CheckMenuRadioItem(pm, CMD_THEME_SYSTEM, CMD_THEME_DARK, CMD_THEME_SYSTEM + (int)GetThemeMode(), MF_BYCOMMAND);
    AppendMenuW(pm, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(pm, MF_STRING | (TabsEnabled() ? MF_CHECKED : 0), CMD_TABS_TOGGLE, tr(L"Open Documents as &Tabs", L"以标签形式打开文档(&T)"));
  }
  POINT pt = {rc.right, rc.top};
  ClientToScreen(h, &pt);
  int c = (int)TrackPopupMenu(pm, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, pt.x, pt.y, 0, h, nullptr);
  DestroyMenu(pm);
  if (c) PostMessageW(h, WM_COMMAND, c, 0);
}

void HomeCommand(HWND h, int id) {
  if (HandleShellCommand(h, id)) { InvalidateRect(h, nullptr, FALSE); return; }
  switch (id) {
    case CMD_NEW_DOC: OpenWriter(L""); break;
    case CMD_NEW_SHEET: OpenSheet(L""); break;
    case CMD_NEW_SLIDES: OpenSlides(L""); break;
    case CMD_OPEN: OpenDialogAndRoute(h); FillRecent(); break;
    case CMD_CLOSE: case CMD_EXIT: PostMessageW(h, WM_CLOSE, 0, 0); break;
    case CMD_ABOUT: case CMD_LICENSE: HandleCommonHelp(h, id); break;
  }
}

int HitHome(POINT p) {
  for (int i = 0; i < 4; i++) if (PtInRect(&g_tiles[i].rc, p)) return i;
  for (int i = 0; i < kNav; i++) if (PtInRect(&g_nav[i].rc, p)) return 100 + i;
  return -1;
}

LRESULT CALLBACK HomeProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  LRESULT mr = 0;
  if (ThemedMenuMessage(h, m, w, l, &mr)) return mr;
  if (m == ThemeChangedMsg()) {
    ApplyThemeToTree(h);
    RedrawWindow(h, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_FRAME);
    return 0;
  }
  switch (m) {
    case WM_CREATE: {
      WindowOpened();
      g_recent = CreateWindowExW(0, L"LISTBOX", L"", WS_CHILD | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS,
                                 0, 0, 10, 10, h, (HMENU)50, nullptr, nullptr);
      SetWindowSubclass(g_recent, RecentSub, 1, 0);
      FillRecent();
      ApplyThemeToTree(h);
      return 0;
    }
    case WM_MEASUREITEM: {
      MEASUREITEMSTRUCT* mi = (MEASUREITEMSTRUCT*)l;
      if (mi->CtlType == ODT_LISTBOX) { mi->itemHeight = Sc(h, 48); return TRUE; }
      break;
    }
    case WM_DRAWITEM: {
      DRAWITEMSTRUCT* di = (DRAWITEMSTRUCT*)l;
      if (di->CtlType == ODT_LISTBOX) { DrawRecentItem(di); return TRUE; }
      break;
    }
    case WM_CTLCOLORLISTBOX: return (LRESULT)CachedBrush(Pal().panel);
    case WM_GETMINMAXINFO: {  // keep the sidebar items, the tiles and the recent list reachable
      RECT wr, cr;
      GetWindowRect(h, &wr);
      GetClientRect(h, &cr);
      MINMAXINFO* mi = (MINMAXINFO*)l;
      mi->ptMinTrackSize.x = Sc(h, 880) + (wr.right - wr.left) - cr.right;
      mi->ptMinTrackSize.y = Sc(h, 480) + (wr.bottom - wr.top) - cr.bottom;
      return 0;
    }
    case WM_SIZE: LayoutHome(h); return 0;
    case WM_ACTIVATE: if (LOWORD(w) != WA_INACTIVE) FillRecent(); return 0;
    case WM_SETTINGCHANGE:
      if (l && wcscmp((const wchar_t*)l, L"ImmersiveColorSet") == 0) RefreshSystemTheme();
      break;
    case WM_DPICHANGED: {
      RECT* r = (RECT*)l;
      SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
      LayoutHome(h);
      return 0;
    }
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(h, &ps);
      RECT rc;
      GetClientRect(h, &rc);
      HDC mdc = CreateCompatibleDC(dc);
      HBITMAP bmp = CreateCompatibleBitmap(dc, std::max<LONG>(1, rc.right), std::max<LONG>(1, rc.bottom));
      HGDIOBJ ob = SelectObject(mdc, bmp);
      PaintHome(h, mdc);
      BitBlt(dc, 0, 0, rc.right, rc.bottom, mdc, 0, 0, SRCCOPY);
      SelectObject(mdc, ob);
      DeleteObject(bmp);
      DeleteDC(mdc);
      EndPaint(h, &ps);
      return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEMOVE: {
      POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
      int hot = HitHome(p);
      if (hot != g_hot) { g_hot = hot; InvalidateRect(h, nullptr, FALSE); }
      SetCursor(LoadCursor(nullptr, hot >= 0 ? IDC_HAND : IDC_ARROW));
      TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, h, 0};
      TrackMouseEvent(&tme);
      return 0;
    }
    case WM_MOUSELEAVE: g_hot = -1; InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_LBUTTONUP: {
      POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
      int hit = HitHome(p);
      if (hit >= 0 && hit < 4) HomeCommand(h, g_tiles[hit].cmd);
      else if (hit >= 100) {
        Nav& n = g_nav[hit - 100];
        if (n.type == NAV_CMD) { if (n.cmd == CMD_NEW_DOC) {
            HMENU pm = CreatePopupMenu();
            AppendMenuStr(pm, CMD_NEW_DOC, tr(L"&Document", L"文字文档(&D)"));
            AppendMenuStr(pm, CMD_NEW_SHEET, tr(L"&Spreadsheet", L"表格(&S)"));
            AppendMenuStr(pm, CMD_NEW_SLIDES, tr(L"&Presentation", L"演示文稿(&P)"));
            AppendMenuW(pm, MF_SEPARATOR, 0, nullptr);
            AppendMenuStr(pm, CMD_NEW_TEMPLATE, tr(L"From &Template...", L"从模板新建(&T)..."));
            POINT pt = {n.rc.right, n.rc.top};
            ClientToScreen(h, &pt);
            int c = (int)TrackPopupMenu(pm, TPM_RETURNCMD, pt.x, pt.y, 0, h, nullptr);
            DestroyMenu(pm);
            if (c) HomeCommand(h, c);
          } else if (n.cmd) HomeCommand(h, n.cmd); }
        else SettingMenu(h, n.type, n.rc);
      }
      return 0;
    }
    case WM_COMMAND:
      if (LOWORD(w) == 50) return 0;
      HomeCommand(h, LOWORD(w));
      return 0;
    case WM_DROPFILES: {
      wchar_t f[MAX_PATH * 2];
      HDROP d = (HDROP)w;
      UINT n = DragQueryFileW(d, 0xFFFFFFFF, nullptr, 0);
      for (UINT i = 0; i < n; i++) if (DragQueryFileW(d, i, f, MAX_PATH * 2)) OpenAny(f, h);
      DragFinish(d);
      return 0;
    }
    case WM_DESTROY:
      RemoveWindowSubclass(g_recent, RecentSub, 1);
      g_home = nullptr;
      g_recent = nullptr;
      WindowClosed();
      return 0;
  }
  return DefWindowProcW(h, m, w, l);
}

void Attach() {
  // Redirected (pipe/file) handles are inherited even by GUI programs: use them if present.
  HANDLE ho = GetStdHandle(STD_OUTPUT_HANDLE), he = GetStdHandle(STD_ERROR_HANDLE);
  bool any = false;
  if (ho && ho != INVALID_HANDLE_VALUE && GetFileType(ho) != FILE_TYPE_UNKNOWN) {
    int fd = _open_osfhandle((intptr_t)ho, _O_TEXT);
    if (fd >= 0 && _dup2(fd, 1) == 0) any = true;
  }
  if (he && he != INVALID_HANDLE_VALUE && GetFileType(he) != FILE_TYPE_UNKNOWN) {
    int fd = _open_osfhandle((intptr_t)he, _O_TEXT);
    if (fd >= 0) _dup2(fd, 2);
  }
  if (any) return;
  if (AttachConsole(ATTACH_PARENT_PROCESS)) {
    FILE* f;
    freopen_s(&f, "CONOUT$", "w", stdout);
    freopen_s(&f, "CONOUT$", "w", stderr);
  }
}

void Usage() {
  Attach();
  printf("QCOM-SmartDesk %ls\n"
         "Usage:\n"
         "  QCOM-SmartDesk.exe [files...]                 open files (docx/doc/rtf/txt, xlsx/xls/csv, pptx/ppt, pdf)\n"
         "  QCOM-SmartDesk.exe --writer | --sheet | --slides   start with a new document\n"
         "  QCOM-SmartDesk.exe --convert <input> <output>  convert without UI; output type by extension\n"
         "        docx/rtf/txt -> docx, rtf, txt, pdf\n"
         "        xlsx/csv     -> xlsx, csv, pdf\n"
         "        pptx         -> pptx, pdf, png (first slide)\n"
         "        pdf          -> png (first page; name%%d.png = every page), pdf (rewrite/repair)\n"
         "  QCOM-SmartDesk.exe --pdf-edit <in.pdf> <out.pdf> <operation>...   edit a PDF without UI\n"
         "        rotate:PAGES:DEG   delete:PAGES   extract:PAGES   move:FROM:TO   blank:POS\n"
         "        insert:[POS:]FILE.pdf   text:PAGE:X:Y:SIZE:RRGGBB:TEXT   image:PAGE:X:Y:W:H:FILE\n"
         "        rect|ellipse|highlight|whiteout|line|arrow:PAGE:X:Y:W:H[:RRGGBB[:WIDTH]]\n"
         "        PAGES = 1,3-5 | all | odd | even; X/Y/W/H in points from the top-left of the page\n"
         "        comments: a-highlight|a-underline|a-strikeout|a-squiggly:PAGE:TEXT[:RRGGBB]  a-note:PAGE:X:Y:TEXT\n"
         "                  a-square|a-circle:PAGE:X:Y:W:H[:RRGGBB[:W]]  a-ink:PAGE:x,y;x,y|...  a-text:PAGE:X:Y:SIZE:RRGGBB:TEXT\n"
         "                  a-delete|a-move|a-contents|a-color:PAGE:INDEX[:...]  flatten-annots\n"
         "        forms/text: fill:FIELD:VALUE  replace-text:PAGE:OLD:NEW\n"
         "        security:   inpassword:PW  password:USER[:OWNER[:aes256|aes128|rc4]]  decrypt\n"
         "        document:   title:|author:|subject:|keywords:TEXT  compress\n"
         "        reports:    dump-text|dump-annots|dump-fields|dump-outline|dump-info:FILE  dump-find:TEXT:FILE\n"
         "  QCOM-SmartDesk.exe --lang en|zh                force the UI language (overrides File > Language)\n"
         "  Legacy binary files (doc/wps, xls/et, ppt/dps) are read like docx, xlsx and pptx (open and --convert).\n"
         "  QCOM-SmartDesk.exe --template writer|sheet|slides <index> <output>   write a built-in template (docx/xlsx/pptx)\n"
         "        writer: 0 resume, 1 letter, 2 report, 3 meeting minutes; sheet: 0 budget, 1 invoice, 2 schedule;\n"
         "        slides: 0 Ocean, 1 Midnight, 2 Fresh, 3 Sunset\n",
         QCOM_SMARTDESK_VERSION_W);
}

}  // namespace

void ShowHome() {
  if (g_home) {
    ShowWindow(g_home, IsIconic(g_home) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(g_home);
    return;
  }
  static bool reg = false;
  if (!reg) {
    WNDCLASSEXW wc = {sizeof(wc)};
    wc.lpfnWndProc = HomeProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"QCSDHomeWnd";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassExW(&wc);
    reg = true;
  }
  int dpi = Dpi(nullptr);
  g_home = CreateWindowExW(WS_EX_ACCEPTFILES, L"QCSDHomeWnd", L"QCOM-SmartDesk", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
                           MulDiv(1180, dpi, 96), MulDiv(720, dpi, 96), nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
  SetAppIcon(g_home, 0);
  SetWindowAccel(g_home, CommonAccel({}));
  ApplyDarkTitleBar(g_home);
  LayoutHome(g_home);
  ShowWindow(g_home, SW_SHOW);
}

void CloseHome() {
  if (g_home) DestroyWindow(g_home);
}

}  // namespace qcsd

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
  using namespace qcsd;
#ifdef _DEBUG
  _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_DEBUG | _CRTDBG_MODE_FILE);
  _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
  _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_DEBUG | _CRTDBG_MODE_FILE);
  _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
  _CrtSetDbgFlag(_CrtSetDbgFlag(_CRTDBG_REPORT_FLAG) | _CRTDBG_CHECK_ALWAYS_DF);
#endif
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  OleInitialize(nullptr);
  INITCOMMONCONTROLSEX icc = {sizeof(icc), ICC_WIN95_CLASSES | ICC_BAR_CLASSES | ICC_TAB_CLASSES};
  InitCommonControlsEx(&icc);
  GdiplusStartupOnce();
  ApplyLanguageSetting();
  InitTheme();
  int argc = 0;
  LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  std::vector<std::wstring> files;
  int mode = 0;
  for (int i = 1; i < argc; i++) {
    std::wstring a = argv[i];
    if (a == L"--lang" && i + 1 < argc) { SetLanguage(std::wstring(argv[++i]).rfind(L"zh", 0) == 0); continue; }
    if (a == L"--help" || a == L"-h" || a == L"/?") { Usage(); return 0; }
    if (a == L"--writer") { mode = 1; continue; }
    if (a == L"--sheet") { mode = 2; continue; }
    if (a == L"--slides") { mode = 3; continue; }
    if (a == L"--pdf-edit") {
      if (i + 2 >= argc) { Usage(); return 1; }
      std::wstring in = argv[i + 1], out = argv[i + 2];
      std::vector<std::wstring> ops;
      for (int k = i + 3; k < argc; k++) ops.push_back(argv[k]);
      Attach();
      int rc = PdfEdit(in, out, ops);
      if (rc == 0) printf("OK: %ls -> %ls (%d operation(s))\n", in.c_str(), out.c_str(), (int)ops.size());
      else fprintf(stderr, "FAILED (%d): %ls\n", rc, in.c_str());
      fflush(stdout);
      fflush(stderr);
      TerminateProcess(GetCurrentProcess(), (UINT)rc);
      return rc;
    }
    if (a == L"--template") {  // --template writer|sheet|slides <index> <output>: writes a built-in template
      if (i + 3 >= argc) { Usage(); return 1; }
      std::wstring k = Lower(argv[i + 1]);
      DocKind kind = k == L"writer" ? DocKind::Writer : k == L"sheet" ? DocKind::Sheet : k == L"slides" ? DocKind::Slides : DocKind::Unknown;
      Attach();
      int rc = WriteBuiltinTemplate(kind, _wtoi(argv[i + 2]), argv[i + 3]) ? 0 : 5;
      if (rc == 0) printf("OK: template %ls %ls -> %ls\n", argv[i + 1], argv[i + 2], argv[i + 3]);
      else fprintf(stderr, "FAILED: template %ls %ls\n", argv[i + 1], argv[i + 2]);
      fflush(stdout);
      fflush(stderr);
      TerminateProcess(GetCurrentProcess(), (UINT)rc);
      return rc;
    }
    if (a == L"--convert") {
      if (i + 2 >= argc) { Usage(); return 1; }
      std::wstring in = argv[i + 1], out = argv[i + 2];
      Attach();
      int rc;
      switch (DetectKind(in)) {
        case DocKind::Writer: rc = WriterConvert(in, out); break;
        case DocKind::Sheet: rc = SheetConvert(in, out); break;
        case DocKind::Slides: rc = SlidesConvert(in, out); break;
        case DocKind::Pdf: rc = PdfConvert(in, out); break;
        default: rc = 9;
      }
      if (rc == 0) printf("OK: %ls -> %ls\n", in.c_str(), out.c_str());
      else fprintf(stderr, "FAILED (%d): %ls -> %ls\n", rc, in.c_str(), out.c_str());
      fflush(stdout);
      fflush(stderr);
      // Skip DLL teardown: the system PDF renderer (Windows.Data.Pdf / D3D11) can fault while
      // unloading at process exit. All files are already written and closed at this point.
      TerminateProcess(GetCurrentProcess(), (UINT)rc);
      return rc;
    }
    files.push_back(a);
  }
  bool any = false;
  WindowOpened();  // guard: a failed open must not end the message loop
  StartAutoSave();  // services.h: AutoSave timer + session lock for crash recovery
  for (auto& f : files) any |= OpenAny(f, nullptr);
  if (mode == 1) any |= OpenWriter(L"") != nullptr;
  if (mode == 2) any |= OpenSheet(L"") != nullptr;
  if (mode == 3) any |= OpenSlides(L"") != nullptr;
  if (!any) ShowHome();
  if (!PendingRecovery().empty()) {  // documents left by a crashed session: offer to recover them
    std::vector<HWND> docs = DocWindows();
    HWND target = g_home ? g_home : docs.empty() ? nullptr : docs.front();
    if (target) PostMessageW(target, WM_COMMAND, CMD_RECOVERY, 0);
  }
  WindowClosed();
  int rc = RunLoop();
  StopAutoSave();  // normal exit: this session's recovery copies are removed
  OleFlushClipboard();  // keep copied data available after exit
  TerminateProcess(GetCurrentProcess(), (UINT)rc);  // see note above
  return rc;
}
