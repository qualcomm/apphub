// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
#include "ribbon.h"
#include "theme.h"
#include <commctrl.h>
#include <uxtheme.h>
#include <windowsx.h>
#include <algorithm>

namespace qcsd {

namespace {

std::map<int, std::wstring>& MenuGlyphs() {
  static std::map<int, std::wstring> m;
  return m;
}

const int kSwatchBase = 0xEF00;
struct Swatch { COLORREF c; const wchar_t* en; const wchar_t* zh; };
const Swatch kSwatches[] = {
    {RGB(0, 0, 0), L"Black", L"黑色"},          {RGB(255, 255, 255), L"White", L"白色"},     {RGB(128, 128, 128), L"Gray", L"灰色"},
    {RGB(192, 0, 0), L"Dark Red", L"深红"},     {RGB(255, 0, 0), L"Red", L"红色"},           {RGB(255, 192, 0), L"Orange", L"橙色"},
    {RGB(255, 255, 0), L"Yellow", L"黄色"},     {RGB(146, 208, 80), L"Light Green", L"浅绿"}, {RGB(0, 176, 80), L"Green", L"绿色"},
    {RGB(0, 176, 240), L"Light Blue", L"浅蓝"}, {RGB(0, 112, 192), L"Blue", L"蓝色"},         {RGB(0, 32, 96), L"Dark Blue", L"深蓝"},
    {RGB(112, 48, 160), L"Purple", L"紫色"},    {RGB(255, 242, 204), L"Light Yellow", L"浅黄"}, {RGB(68, 114, 196), L"Blue-Gray", L"蓝灰"},
};
const int kSwatchCount = (int)(sizeof(kSwatches) / sizeof(kSwatches[0]));

int CALLBACK EnumFam(const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM l) { *(bool*)l = true; return 0; }

std::wstring KeyName(BYTE fVirt, WORD key) {
  std::wstring s;
  if (fVirt & FCONTROL) s += L"Ctrl+";
  if (fVirt & FSHIFT) s += L"Shift+";
  if (fVirt & FALT) s += L"Alt+";
  if (!(fVirt & FVIRTKEY)) { s += (wchar_t)key; return s; }
  if ((key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9')) s += (wchar_t)key;
  else if (key >= VK_F1 && key <= VK_F24) s += Fmt(L"F%d", key - VK_F1 + 1);
  else {
    switch (key) {
      case VK_OEM_PLUS: s += L"="; break;
      case VK_OEM_MINUS: s += L"-"; break;
      case VK_ADD: s += L"Num +"; break;
      case VK_SUBTRACT: s += L"Num -"; break;
      case VK_OEM_COMMA: s += L","; break;
      case VK_OEM_PERIOD: s += L"."; break;
      case VK_OEM_4: s += L"["; break;
      case VK_OEM_6: s += L"]"; break;
      case VK_RETURN: s += L"Enter"; break;
      case VK_DELETE: s += L"Del"; break;
      case VK_ESCAPE: s += L"Esc"; break;
      case VK_TAB: s += L"Tab"; break;
      case VK_PRIOR: s += L"PgUp"; break;
      case VK_NEXT: s += L"PgDn"; break;
      case VK_HOME: s += L"Home"; break;
      case VK_END: s += L"End"; break;
      case VK_UP: s += L"Up"; break;
      case VK_DOWN: s += L"Down"; break;
      case VK_LEFT: s += L"Left"; break;
      case VK_RIGHT: s += L"Right"; break;
      default: {
        wchar_t b[32] = {};
        GetKeyNameTextW((LONG)(MapVirtualKeyW(key, MAPVK_VK_TO_VSC) << 16), b, 32);
        s += b;
      }
    }
  }
  return s;
}

// Combo boxes select their whole text on WM_SETTEXT; an unfocused combo would show that
// selection after its window was hidden and shown again (document tabs), so drop it.
LRESULT CALLBACK ComboSub(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
  if (m == WM_SETTEXT) {
    LRESULT r = DefSubclassProc(h, m, w, l);
    HWND f = GetFocus();
    if (f != h && GetParent(f) != h) SendMessageW(h, CB_SETEDITSEL, 0, MAKELPARAM(-1, 0));
    return r;
  }
  if (m == WM_NCDESTROY) RemoveWindowSubclass(h, ComboSub, 1);
  return DefSubclassProc(h, m, w, l);
}

// Enter in an editable ribbon combo applies the typed value: handing focus back to the document window
// raises CBN_KILLFOCUS, which is where the windows read the text.
LRESULT CALLBACK ComboEditSub(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
  HWND combo = GetParent(h);
  if (m == WM_KEYDOWN && w == VK_RETURN && !SendMessageW(combo, CB_GETDROPPEDSTATE, 0, 0)) {
    SetFocus(GetParent(GetParent(combo)));  // combo -> ribbon -> document window
    return 0;
  }
  if (m == WM_CHAR && w == L'\r' && !SendMessageW(combo, CB_GETDROPPEDSTATE, 0, 0)) return 0;  // no beep; an open list needs it
  if (m == WM_NCDESTROY) RemoveWindowSubclass(h, ComboEditSub, 1);
  return DefSubclassProc(h, m, w, l);
}

// ---- themed popup menus: items are converted to owner-draw while the popup is open
struct MenuItemData {
  std::wstring text;  // original text ("&Save\tCtrl+S")
  UINT id = 0, type = 0, state = 0;
  bool sub = false;
};
struct OpenPopup { HMENU menu; std::vector<MenuItemData*> items; };
std::vector<OpenPopup>& Popups() {
  static std::vector<OpenPopup> v;
  return v;
}
bool IsOurItem(ULONG_PTR data) {
  for (auto& p : Popups())
    for (auto* d : p.items)
      if ((ULONG_PTR)d == data) return true;
  return false;
}

void ConvertPopup(HMENU m) {
  for (auto& p : Popups()) if (p.menu == m) return;
  OpenPopup op{m, {}};
  int n = GetMenuItemCount(m);
  for (int i = 0; i < n; i++) {
    wchar_t buf[512] = {};
    MENUITEMINFOW mi = {sizeof(mi)};
    mi.fMask = MIIM_ID | MIIM_SUBMENU | MIIM_FTYPE | MIIM_STATE | MIIM_STRING | MIIM_DATA;
    mi.dwTypeData = buf;
    mi.cch = 511;
    if (!GetMenuItemInfoW(m, i, TRUE, &mi)) continue;
    if (mi.fType & MFT_OWNERDRAW) continue;  // somebody else's owner-draw item
    auto* d = new MenuItemData();
    d->text = buf;
    d->id = mi.wID;
    d->type = mi.fType;
    d->state = mi.fState;
    d->sub = mi.hSubMenu != nullptr;
    MENUITEMINFOW o = {sizeof(o)};
    o.fMask = MIIM_FTYPE | MIIM_DATA;
    o.fType = (mi.fType & (MFT_SEPARATOR | MFT_RADIOCHECK)) | MFT_OWNERDRAW;
    o.dwItemData = (ULONG_PTR)d;
    SetMenuItemInfoW(m, i, TRUE, &o);
    op.items.push_back(d);
  }
  MENUINFO info = {sizeof(info)};
  info.fMask = MIM_BACKGROUND;
  info.hbrBack = CachedBrush(Pal().panel);
  SetMenuInfo(m, &info);
  Popups().push_back(op);
}

void RestorePopup(HMENU m) {
  auto& v = Popups();
  for (size_t k = 0; k < v.size(); k++) {
    if (v[k].menu != m) continue;
    if (IsMenu(m)) {
      int n = GetMenuItemCount(m);
      for (int i = 0; i < n; i++) {
        MENUITEMINFOW mi = {sizeof(mi)};
        mi.fMask = MIIM_DATA | MIIM_FTYPE;
        if (!GetMenuItemInfoW(m, i, TRUE, &mi) || !(mi.fType & MFT_OWNERDRAW)) continue;
        MenuItemData* d = nullptr;
        for (auto* x : v[k].items) if ((ULONG_PTR)x == mi.dwItemData) d = x;
        if (!d) continue;
        MENUITEMINFOW o = {sizeof(o)};
        o.fMask = MIIM_FTYPE | MIIM_DATA | ((d->type & MFT_SEPARATOR) ? 0 : MIIM_STRING);
        o.fType = d->type & ~MFT_OWNERDRAW;
        o.dwItemData = 0;
        o.dwTypeData = (LPWSTR)d->text.c_str();
        SetMenuItemInfoW(m, i, TRUE, &o);
      }
      MENUINFO info = {sizeof(info)};
      info.fMask = MIM_BACKGROUND;
      info.hbrBack = nullptr;
      SetMenuInfo(m, &info);
    }
    for (auto* d : v[k].items) delete d;
    v.erase(v.begin() + k);
    return;
  }
}

int MS(HWND h, int v) { return MulDiv(v, Dpi(h), 96); }

void MeasureMenuItem(HWND h, MEASUREITEMSTRUCT* mi) {
  auto* d = (MenuItemData*)mi->itemData;
  if (d->type & MFT_SEPARATOR) { mi->itemWidth = MS(h, 40); mi->itemHeight = MS(h, 9); return; }
  HDC dc = GetDC(h);
  HFONT f = UiFont(Dpi(h), 9);
  HGDIOBJ of = SelectObject(dc, f);
  std::wstring label = d->text, accel;
  size_t t = label.find(L'\t');
  if (t != std::wstring::npos) { accel = label.substr(t + 1); label.resize(t); }
  RECT r1 = {0, 0, 0, 0}, r2 = {0, 0, 0, 0};
  DrawTextW(dc, label.c_str(), -1, &r1, DT_CALCRECT | DT_SINGLELINE);
  if (!accel.empty()) DrawTextW(dc, accel.c_str(), -1, &r2, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
  SelectObject(dc, of);
  DeleteObject(f);
  ReleaseDC(h, dc);
  int w = MS(h, 40) + r1.right + (accel.empty() ? 0 : MS(h, 36) + r2.right) + MS(h, 30);
  // the system adds the width of a check mark; compensate so the menu is not overly wide
  mi->itemWidth = std::max(MS(h, 120), w - GetSystemMetrics(SM_CXMENUCHECK));
  mi->itemHeight = MS(h, 30);
}

void DrawMenuItem(HWND h, DRAWITEMSTRUCT* di) {
  auto* d = (MenuItemData*)di->itemData;
  const Palette& p = Pal();
  HDC dc = di->hDC;
  RECT r = di->rcItem;
  FillSolid(dc, r, p.panel);
  if (d->type & MFT_SEPARATOR) {
    int cy = (r.top + r.bottom) / 2;
    RECT l = {r.left + MS(h, 8), cy, r.right - MS(h, 8), cy + 1};
    FillSolid(dc, l, p.separator);
    ExcludeClipRect(dc, r.left, r.top, r.right, r.bottom);
    return;
  }
  bool sel = (di->itemState & ODS_SELECTED) != 0, dis = (di->itemState & (ODS_GRAYED | ODS_DISABLED)) != 0;
  bool chk = (di->itemState & ODS_CHECKED) != 0;
  if (sel && !dis) {
    RECT b = r;
    InflateRect(&b, -MS(h, 4), -MS(h, 1));
    FillRound(dc, b, MS(h, 6), p.hover, p.hover);
  }
  SetBkMode(dc, TRANSPARENT);
  COLORREF col = dis ? p.textDisabled : p.text;
  int dpi = Dpi(h);
  RECT g = {r.left + MS(h, 8), r.top + MS(h, 3), r.left + MS(h, 34), r.bottom - MS(h, 3)};
  int id = (int)d->id;
  auto gl = MenuGlyphs().find(id);
  HFONT icon = CreateFontW(-MulDiv(11, dpi, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, IconFontName());
  if (chk) {
    RECT cb = g;
    FillRound(dc, cb, MS(h, 5), p.checked, p.checkedBorder);
  }
  HGDIOBJ of = SelectObject(dc, icon);
  SetTextColor(dc, col);
  if (id >= kSwatchBase && id < kSwatchBase + kSwatchCount && !d->sub) {
    int s = MS(h, 14), cx = (g.left + g.right) / 2, cy = (g.top + g.bottom) / 2;
    RECT sw = {cx - s / 2, cy - s / 2, cx + s / 2, cy + s / 2};
    FillSolid(dc, sw, kSwatches[id - kSwatchBase].c);
    FrameRect(dc, &sw, CachedBrush(RGB(128, 128, 128)));
  } else if (gl != MenuGlyphs().end() && !d->sub) {
    DrawTextW(dc, gl->second.c_str(), -1, &g, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
  } else if (chk) {
    DrawTextW(dc, (d->type & MFT_RADIOCHECK) ? L"\uE915" : L"\uE73E", -1, &g, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
  }
  HFONT f = UiFont(dpi, 9);
  SelectObject(dc, f);
  std::wstring label = d->text, accel;
  size_t t = label.find(L'\t');
  if (t != std::wstring::npos) { accel = label.substr(t + 1); label.resize(t); }
  UINT pf = (di->itemState & ODS_NOACCEL) ? DT_HIDEPREFIX : 0;
  RECT tr = {r.left + MS(h, 42), r.top, r.right - MS(h, 26), r.bottom};
  DrawTextW(dc, label.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | pf);
  if (!accel.empty()) {
    SetTextColor(dc, dis ? p.textDisabled : p.textDim);
    DrawTextW(dc, accel.c_str(), -1, &tr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
  }
  if (d->sub) {
    SelectObject(dc, icon);
    SetTextColor(dc, col);
    RECT ar = {r.right - MS(h, 26), r.top, r.right - MS(h, 8), r.bottom};
    DrawTextW(dc, L"\uE76C", -1, &ar, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
  }
  SelectObject(dc, of);
  DeleteObject(f);
  DeleteObject(icon);
  ExcludeClipRect(dc, r.left, r.top, r.right, r.bottom);  // suppress the system sub-menu arrow
}

}  // namespace

const wchar_t* IconFontName() {
  static const wchar_t* name = nullptr;
  if (!name) {
    HDC dc = GetDC(nullptr);
    LOGFONTW lf = {};
    lf.lfCharSet = DEFAULT_CHARSET;
    wcscpy_s(lf.lfFaceName, L"Segoe Fluent Icons");
    bool found = false;
    EnumFontFamiliesExW(dc, &lf, EnumFam, (LPARAM)&found, 0);
    ReleaseDC(nullptr, dc);
    name = found ? L"Segoe Fluent Icons" : L"Segoe MDL2 Assets";
  }
  return name;
}

void SetMenuGlyph(int cmd, const wchar_t* glyph) {
  if (cmd && glyph && *glyph) MenuGlyphs()[cmd] = glyph;
}

bool ThemedMenuMessage(HWND h, UINT m, WPARAM w, LPARAM l, LRESULT* result) {
  switch (m) {
    case WM_INITMENUPOPUP:
      if (HIWORD(l)) return false;  // window (system) menu: leave alone
      ConvertPopup((HMENU)w);
      return false;  // let the window handle it too
    case WM_UNINITMENUPOPUP:
      RestorePopup((HMENU)w);
      return false;
    case WM_EXITMENULOOP:
      while (!Popups().empty()) RestorePopup(Popups().back().menu);
      return false;
    case WM_MEASUREITEM: {
      MEASUREITEMSTRUCT* mi = (MEASUREITEMSTRUCT*)l;
      if (mi->CtlType != ODT_MENU || !IsOurItem(mi->itemData)) return false;
      MeasureMenuItem(h, mi);
      *result = TRUE;
      return true;
    }
    case WM_DRAWITEM: {
      DRAWITEMSTRUCT* di = (DRAWITEMSTRUCT*)l;
      if (di->CtlType != ODT_MENU || !IsOurItem(di->itemData)) return false;
      DrawMenuItem(h, di);
      *result = TRUE;
      return true;
    }
    case WM_MENUCHAR: {
      HMENU menu = (HMENU)l;
      wchar_t ch = (wchar_t)towlower((wint_t)LOWORD(w));
      int n = GetMenuItemCount(menu);
      for (int i = 0; i < n; i++) {
        MENUITEMINFOW mi = {sizeof(mi)};
        mi.fMask = MIIM_DATA | MIIM_FTYPE | MIIM_SUBMENU;
        if (!GetMenuItemInfoW(menu, i, TRUE, &mi) || !IsOurItem(mi.dwItemData)) continue;
        auto* d = (MenuItemData*)mi.dwItemData;
        size_t a = d->text.find(L'&');
        if (a != std::wstring::npos && a + 1 < d->text.size() && (wchar_t)towlower(d->text[a + 1]) == ch) {
          *result = MAKELRESULT(i, mi.hSubMenu ? MNC_SELECT : MNC_EXECUTE);
          return true;
        }
      }
      return false;
    }
  }
  return false;
}

// ------------------------------------------------------------------ building

HWND Ribbon::Create(HWND parent, int accentKind) {
  static bool reg = false;
  if (!reg) {
    WNDCLASSW wc = {};
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = Proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"QCSDRibbon";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    reg = true;
  }
  parent_ = parent;
  accentKind_ = accentKind;
  dpi_ = Dpi(parent);
  collapsed_ = GetSettingInt(L"RibbonCollapsed", 0) != 0;
  hwnd_ = CreateWindowExW(0, L"QCSDRibbon", L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, 100, 40, parent, nullptr,
                          GetModuleHandleW(nullptr), this);
  Fonts();
  ThemeControls();
  tip_ = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0, 0, 0, 0, hwnd_, nullptr, nullptr, nullptr);
  SendMessageW(tip_, TTM_SETMAXTIPWIDTH, 0, MulDiv(340, dpi_, 96));
  auto addTool = [&](UINT_PTR id) {
    TOOLINFOW ti = {sizeof(ti)};
    ti.uFlags = TTF_SUBCLASS;
    ti.hwnd = hwnd_;
    ti.uId = id;
    ti.lpszText = LPSTR_TEXTCALLBACKW;
    SendMessageW(tip_, TTM_ADDTOOLW, 0, (LPARAM)&ti);
  };
  addTool(20000);  // file
  addTool(20001);  // collapse
  return hwnd_;
}

void Ribbon::Fonts() {
  for (HFONT* f : {&iconFont_, &bigIconFont_, &textFont_, &tabFont_, &smallIcon_})
    if (*f) { DeleteObject(*f); *f = nullptr; }
  iconFont_ = CreateFontW(-MulDiv(12, dpi_, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, IconFontName());
  bigIconFont_ = CreateFontW(-MulDiv(19, dpi_, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, IconFontName());
  smallIcon_ = CreateFontW(-MulDiv(6, dpi_, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, IconFontName());
  textFont_ = UiFont(dpi_, 9);
  tabFont_ = UiFont(dpi_, 9);
  for (auto& it : items_)
    if (it.ctl) SendMessageW(it.ctl, WM_SETFONT, (WPARAM)textFont_, TRUE);
}

int Ribbon::Tab(const wchar_t* name) {
  TabInfo t;
  t.name = name ? name : L"";
  tabs_.push_back(t);
  return (int)tabs_.size() - 1;
}

void Ribbon::Group(const wchar_t* name) {
  if (tabs_.empty()) Tab(L"");
  GroupInfo g;
  g.name = name ? name : L"";
  g.tab = (int)tabs_.size() - 1;
  groups_.push_back(g);
  tabs_.back().groups.push_back((int)groups_.size() - 1);
  pendingRow_ = pendingCol_ = false;
}

void Ribbon::Row() { pendingRow_ = true; }
void Ribbon::Column() { pendingCol_ = true; }

void Ribbon::Add(Kind k, int cmd, const wchar_t* glyph, const wchar_t* label, const wchar_t* tip, int flags, RbMenu menu) {
  if (groups_.empty()) Group(L"");
  Item it;
  it.kind = k;
  it.cmd = cmd;
  it.flags = flags;
  it.glyph = glyph ? glyph : L"";
  it.label = label ? label : L"";
  it.tip = tip ? tip : L"";
  it.menu = std::move(menu);
  it.tab = groups_.back().tab;
  it.group = (int)groups_.size() - 1;
  it.newRow = pendingRow_;
  it.newCol = pendingCol_;
  pendingRow_ = pendingCol_ = false;
  if (!(flags & (RB_TEXT | RB_SYMBOL))) SetMenuGlyph(cmd, it.glyph.c_str());
  items_.push_back(std::move(it));
  int idx = (int)items_.size() - 1;
  groups_.back().items.push_back(idx);
  if (k != K_COMBO && k != K_EDIT && tip_) {
    TOOLINFOW ti = {sizeof(ti)};
    ti.uFlags = TTF_SUBCLASS;
    ti.hwnd = hwnd_;
    ti.uId = idx + 1;
    ti.lpszText = LPSTR_TEXTCALLBACKW;
    SendMessageW(tip_, TTM_ADDTOOLW, 0, (LPARAM)&ti);
  }
}

void Ribbon::Large(int cmd, const wchar_t* glyph, const wchar_t* label, const wchar_t* tip, int flags, RbMenu menu) {
  Add(K_LARGE, cmd, glyph, label, tip, flags, std::move(menu));
}
void Ribbon::Small(int cmd, const wchar_t* glyph, const wchar_t* label, const wchar_t* tip, int flags, RbMenu menu) {
  Add(K_SMALL, cmd, glyph, label, tip, flags, std::move(menu));
}
void Ribbon::Icon(int cmd, const wchar_t* glyph, const wchar_t* tip, int flags, RbMenu menu) {
  Add(K_ICON, cmd, glyph, nullptr, tip, flags, std::move(menu));
}
void Ribbon::ColorSplit(int cmd, int pickCmd, const wchar_t* glyph, const wchar_t* tip, COLORREF* color, RbMenu extra) {
  Add(K_ICON, cmd, glyph, nullptr, tip, RB_SPLIT, std::move(extra));
  Item& it = items_.back();
  it.pickCmd = pickCmd;
  it.color = color;
  it.colorMenu = true;
  if (color) SetColorBar(cmd, *color);
  SetMenuGlyph(pickCmd, L"\uE790");
}

HWND Ribbon::Combo(int cmd, int width, bool editable, const wchar_t* tip) {
  Add(K_COMBO, cmd, nullptr, nullptr, tip, 0, {});
  Item& it = items_.back();
  it.ctlW = width;
  it.ctl = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VSCROLL | WS_TABSTOP | (editable ? CBS_DROPDOWN : CBS_DROPDOWNLIST) | CBS_AUTOHSCROLL,
                           0, 0, MulDiv(width, dpi_, 96), MulDiv(300, dpi_, 96), hwnd_, (HMENU)(INT_PTR)cmd, nullptr, nullptr);
  SendMessageW(it.ctl, WM_SETFONT, (WPARAM)textFont_, TRUE);
  if (editable) {
    SetWindowSubclass(it.ctl, ComboSub, 1, 0);
    SetWindowSubclass(GetWindow(it.ctl, GW_CHILD), ComboEditSub, 1, 0);
  }
  HWND ctl = it.ctl;
  for (HWND h : {ctl, GetWindow(ctl, GW_CHILD)}) {
    if (!h) continue;
    TOOLINFOW ti = {sizeof(ti)};
    ti.uFlags = TTF_SUBCLASS | TTF_IDISHWND;
    ti.hwnd = hwnd_;
    ti.uId = (UINT_PTR)h;
    ti.lpszText = LPSTR_TEXTCALLBACKW;
    SendMessageW(tip_, TTM_ADDTOOLW, 0, (LPARAM)&ti);
  }
  ThemeControls();
  return ctl;
}

HWND Ribbon::Edit(int cmd, int width, const wchar_t* tip) {
  Add(K_EDIT, cmd, nullptr, nullptr, tip, 0, {});
  Item& it = items_.back();
  it.ctlW = width;
  it.ctl = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_BORDER | ES_AUTOHSCROLL | ES_CENTER, 0, 0, MulDiv(width, dpi_, 96), MulDiv(22, dpi_, 96), hwnd_,
                           (HMENU)(INT_PTR)cmd, nullptr, nullptr);
  SendMessageW(it.ctl, WM_SETFONT, (WPARAM)textFont_, TRUE);
  TOOLINFOW ti = {sizeof(ti)};
  ti.uFlags = TTF_SUBCLASS | TTF_IDISHWND;
  ti.hwnd = hwnd_;
  ti.uId = (UINT_PTR)it.ctl;
  ti.lpszText = LPSTR_TEXTCALLBACKW;
  SendMessageW(tip_, TTM_ADDTOOLW, 0, (LPARAM)&ti);
  return it.ctl;
}

void Ribbon::SetMenuBuilder(int cmd, std::function<void(HMENU)> fill) { builders_[cmd] = std::move(fill); }

void Ribbon::Quick(int cmd, const wchar_t* glyph, const wchar_t* tip) {
  quick_.push_back({cmd, glyph ? glyph : L"", tip ? tip : L"", {}});
  SetMenuGlyph(cmd, glyph);
  TOOLINFOW ti = {sizeof(ti)};
  ti.uFlags = TTF_SUBCLASS;
  ti.hwnd = hwnd_;
  ti.uId = 10000 + quick_.size() - 1;
  ti.lpszText = LPSTR_TEXTCALLBACKW;
  SendMessageW(tip_, TTM_ADDTOOLW, 0, (LPARAM)&ti);
}

// ------------------------------------------------------------------ state

void Ribbon::SetChecked(int cmd, bool on) {
  bool was = checked_.count(cmd) != 0;
  if (was == on) return;
  if (on) checked_.insert(cmd); else checked_.erase(cmd);
  for (auto& it : items_)
    if (it.cmd == cmd && it.visible) InvalidateRect(hwnd_, &it.rc, FALSE);
}

void Ribbon::SetEnabled(int cmd, bool on) {
  bool was = disabled_.count(cmd) == 0;
  if (was == on) return;
  if (on) disabled_.erase(cmd); else disabled_.insert(cmd);
  for (auto& it : items_) {
    if (it.cmd != cmd) continue;
    if (it.ctl) EnableWindow(it.ctl, on);
    else if (it.visible) InvalidateRect(hwnd_, &it.rc, FALSE);
  }
}

void Ribbon::SetColorBar(int cmd, COLORREF c) {
  bars_[cmd] = c;
  for (auto& it : items_)
    if (it.cmd == cmd && it.visible) InvalidateRect(hwnd_, &it.rc, FALSE);
}

void Ribbon::SelectTab(int index) {
  if (index < 0 || index >= (int)tabs_.size()) return;
  curTab_ = index;
  Layout(width_);
}

int Ribbon::Height() const {
  int tabRow = MulDiv(30, dpi_, 96);
  return collapsed_ ? tabRow + MulDiv(2, dpi_, 96) : tabRow + MulDiv(100, dpi_, 96);
}

void Ribbon::SetCollapsed(bool c) {
  if (c == collapsed_) return;
  collapsed_ = c;
  SetSettingInt(L"RibbonCollapsed", c ? 1 : 0);
  Layout(width_);
  if (onHeightChanged) onHeightChanged();
}

void Ribbon::SetDpi(int dpi) {
  if (dpi == dpi_) return;
  dpi_ = dpi;
  Fonts();
  SendMessageW(tip_, TTM_SETMAXTIPWIDTH, 0, MulDiv(340, dpi_, 96));
}

void Ribbon::OnThemeChanged() {
  ThemeControls();
  InvalidateRect(hwnd_, nullptr, FALSE);
  for (auto& it : items_)
    if (it.ctl) RedrawWindow(it.ctl, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
}

void Ribbon::ThemeControls() {
  bool dark = IsDarkTheme();
  AllowDarkMode(hwnd_);
  for (auto& it : items_)
    if (it.kind == K_COMBO && it.ctl) SetWindowTheme(it.ctl, dark ? L"DarkMode_CFD" : nullptr, nullptr);
}

// ------------------------------------------------------------------ layout

int Ribbon::TextW(HFONT f, const std::wstring& s) {
  if (s.empty()) return 0;
  HDC dc = GetDC(hwnd_);
  HGDIOBJ o = SelectObject(dc, f);
  SIZE sz = {};
  GetTextExtentPoint32W(dc, s.c_str(), (int)s.size(), &sz);
  SelectObject(dc, o);
  ReleaseDC(hwnd_, dc);
  return sz.cx;
}

static void SplitLabel(const std::wstring& s, std::wstring& a, std::wstring& b, int maxOne, const std::function<int(const std::wstring&)>& w) {
  a = s;
  b.clear();
  if (w(s) <= maxOne) return;
  size_t best = std::wstring::npos;
  int bestW = 1 << 30;
  for (size_t i = 0; i < s.size(); i++) {
    if (s[i] != L' ') continue;
    int m = std::max(w(s.substr(0, i)), w(s.substr(i + 1)));
    if (m < bestW) { bestW = m; best = i; }
  }
  if (best == std::wstring::npos) return;
  a = s.substr(0, best);
  b = s.substr(best + 1);
}

int Ribbon::MeasureItem(Item& it) {
  auto S = [&](int v) { return MulDiv(v, dpi_, 96); };
  bool hasMenu = !it.menu.empty() || it.colorMenu || builders_.count(it.cmd);
  switch (it.kind) {
    case K_LARGE: {
      std::wstring a, b;
      SplitLabel(it.label, a, b, S(58), [&](const std::wstring& s) { return TextW(textFont_, s); });
      int w1 = TextW(textFont_, a), w2 = TextW(textFont_, b);
      if (hasMenu) { if (b.empty()) w1 += S(12); else w2 += S(12); }
      return std::max(S(46), std::max(w1, w2) + S(12));
    }
    case K_SMALL: return S(28) + TextW(textFont_, it.label) + S(8) + (hasMenu ? S(14) : 0);
    case K_ICON: {
      int w = S(28);
      if (it.flags & (RB_TEXT | RB_SYMBOL)) {
        HFONT f = CreateFontW(-MulDiv(11, dpi_, 72), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                              (it.flags & RB_SYMBOL) ? L"Segoe UI Symbol" : L"Times New Roman");
        w = std::max(w, TextW(f, it.glyph) + S(12));
        DeleteObject(f);
      }
      return w + (hasMenu ? S(13) : 0);
    }
    case K_COMBO: case K_EDIT: return S(it.ctlW);
  }
  return S(28);
}

int Ribbon::LayoutGroup(GroupInfo& g, int x0, bool place) {
  auto S = [&](int v) { return MulDiv(v, dpi_, 96); };
  int tabRow = S(30);
  int top = tabRow + S(5), contentH = S(72), rowH = S(24);
  int x = x0 + S(5);
  struct Cell { int idx, row, xoff, w; };
  std::vector<Cell> col;
  bool inCol = false, lastSmall = false;
  int rows = 0, rowX = 0, colW = 0;
  auto flush = [&]() {
    if (!inCol) return;
    int slot = contentH / std::max(1, rows);
    for (auto& c : col) {
      Item& it = items_[c.idx];
      int h = rowH - S(2);
      if (it.ctl) {
        RECT wr;
        GetWindowRect(it.ctl, &wr);
        h = it.kind == K_EDIT ? S(22) : (wr.bottom - wr.top);
      }
      int y = top + slot * c.row + (slot - h) / 2;
      if (place) {
        it.rc = {x + c.xoff, y, x + c.xoff + c.w, y + h};
        if (it.ctl) SetWindowPos(it.ctl, nullptr, it.rc.left, y, c.w, it.kind == K_COMBO ? S(300) : h, SWP_NOZORDER | SWP_NOACTIVATE);
      }
    }
    x += colW + S(4);
    col.clear();
    inCol = false;
  };
  for (int idx : g.items) {
    Item& it = items_[idx];
    int w = MeasureItem(it);
    if (it.kind == K_LARGE) {
      flush();
      if (place) it.rc = {x, top, x + w, top + contentH};
      x += w + S(2);
      lastSmall = false;
      continue;
    }
    if (!inCol || it.newCol) {
      flush();
      inCol = true;
      rows = 1;
      rowX = 0;
      colW = 0;
    } else if ((it.newRow || it.kind == K_SMALL || lastSmall) && rowX > 0) {
      if (rows == 3) {
        flush();
        inCol = true;
        rows = 1;
        colW = 0;
      } else rows++;
      rowX = 0;
    }
    col.push_back({idx, rows - 1, rowX, w});
    rowX += w + S(2);
    colW = std::max(colW, rowX - S(2));
    lastSmall = it.kind == K_SMALL;
  }
  flush();
  int w = x - x0 + S(2);
  int lw = TextW(textFont_, g.name) + S(16);
  if (lw > w) {
    // centre narrow content under a wide label
    int dx = (lw - w) / 2;
    if (place)
      for (int idx : g.items) {
        Item& it = items_[idx];
        OffsetRect(&it.rc, dx, 0);
        if (it.ctl) SetWindowPos(it.ctl, nullptr, it.rc.left, it.rc.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
      }
    w = lw;
  }
  return w;
}

int Ribbon::MinWidth() {
  if (!hwnd_ || !tabFont_) return 0;
  auto S = [&](int v) { return MulDiv(v, dpi_, 96); };
  int x = S(4) + TextW(tabFont_, tr(L"File", L"文件")) + S(30) + S(8);
  for (auto& t : tabs_) x += TextW(tabFont_, t.name) + S(8);
  return x + S(8) + S(30) * (int)quick_.size() + S(6) + S(30) + S(4);
}

int Ribbon::Layout(int width) {
  if (!hwnd_) return 0;
  width_ = width;
  auto S = [&](int v) { return MulDiv(v, dpi_, 96); };
  int tabRow = S(30);
  // tab row
  int x = S(4);
  fileRc_ = {x, S(4), x + TextW(tabFont_, tr(L"File", L"文件")) + S(30), tabRow - S(4)};
  x = fileRc_.right + S(8);
  // Tab padding shrinks (24 -> 8 DIPs) when the window is too narrow for the tabs next to the quick-access buttons.
  int tabPad = S(24);
  {
    int textSum = 0;
    for (auto& t : tabs_) textSum += TextW(tabFont_, t.name);
    int room = width - S(4) - S(30) - S(6) - S(30) * (int)quick_.size() - S(8) - x;
    int n = std::max<int>(1, (int)tabs_.size());
    tabPad = std::max(S(8), std::min(S(24), (room - textSum) / n));
  }
  for (auto& t : tabs_) {
    int w = TextW(tabFont_, t.name) + tabPad;
    t.rc = {x, S(2), x + w, tabRow};
    x += w;
  }
  int rx = width - S(4);
  collapseRc_ = {rx - S(30), S(3), rx, tabRow - S(3)};
  rx = collapseRc_.left - S(6);
  for (int i = (int)quick_.size() - 1; i >= 0; i--) {
    quick_[i].rc = {rx - S(30), S(3), rx, tabRow - S(3)};
    rx -= S(30);
  }
  // groups
  for (auto& it : items_) it.visible = false;
  for (auto& g : groups_) { g.rc = {}; g.collapsed = false; }
  if (!collapsed_ && curTab_ < (int)tabs_.size()) {
    TabInfo& t = tabs_[curTab_];
    int avail = width - S(16);
    int total = 0;
    for (int gi : t.groups) { groups_[gi].fullW = LayoutGroup(groups_[gi], 0, false); total += groups_[gi].fullW + S(1); }
    for (int k = (int)t.groups.size() - 1; k >= 0 && total > avail; k--) {
      GroupInfo& g = groups_[t.groups[k]];
      int cw = std::max(S(56), TextW(textFont_, g.name) + S(24));
      if (cw >= g.fullW) continue;
      total -= g.fullW - cw;
      g.collapsed = true;
      g.fullW = cw;
    }
    int gx = S(8);
    for (int gi : t.groups) {
      GroupInfo& g = groups_[gi];
      int w = g.collapsed ? g.fullW : LayoutGroup(g, gx, true);
      g.rc = {gx, tabRow + S(2), gx + w, tabRow + S(98)};
      if (!g.collapsed)
        for (int idx : g.items) items_[idx].visible = true;
      gx += w + S(1);
    }
  }
  for (auto& it : items_) {
    if (it.kind == K_ICON || it.kind == K_SMALL || it.kind == K_LARGE) {
      bool split = (it.flags & RB_SPLIT) && (!it.menu.empty() || it.colorMenu || builders_.count(it.cmd));
      it.arrow = {};
      if (split) {
        if (it.kind == K_LARGE) { it.arrow = it.rc; it.arrow.top = it.rc.top + S(40); }
        else { it.arrow = it.rc; it.arrow.left = it.rc.right - S(13); }
      }
    }
    if (it.ctl) ShowWindow(it.ctl, it.visible ? SW_SHOWNA : SW_HIDE);
  }
  SyncTools();
  InvalidateRect(hwnd_, nullptr, FALSE);
  return Height();
}

void Ribbon::SyncTools() {
  if (!tip_) return;
  auto set = [&](UINT_PTR id, RECT r) {
    TOOLINFOW ti = {sizeof(ti)};
    ti.hwnd = hwnd_;
    ti.uId = id;
    ti.rect = r;
    SendMessageW(tip_, TTM_NEWTOOLRECTW, 0, (LPARAM)&ti);
  };
  for (size_t i = 0; i < items_.size(); i++)
    if (!items_[i].ctl) set(i + 1, items_[i].visible ? items_[i].rc : RECT{});
  for (size_t i = 0; i < quick_.size(); i++) set(10000 + i, quick_[i].rc);
  set(20000, fileRc_);
  set(20001, collapseRc_);
}

// ------------------------------------------------------------------ tooltips

std::wstring Ribbon::Shortcut(int cmd) {
  HACCEL a = (HACCEL)GetPropW(parent_, L"QCSDAccel");
  if (!a || !cmd) return L"";
  int n = CopyAcceleratorTableW(a, nullptr, 0);
  std::vector<ACCEL> v(n);
  CopyAcceleratorTableW(a, v.data(), n);
  const ACCEL* best = nullptr;
  for (auto& e : v) {
    if (e.cmd != cmd) continue;
    bool numpad = (e.fVirt & FVIRTKEY) && (e.key == VK_ADD || e.key == VK_SUBTRACT);
    if (!best || (!numpad && (best->key == VK_ADD || best->key == VK_SUBTRACT))) best = &e;
  }
  return best ? KeyName(best->fVirt, best->key) : L"";
}

std::wstring Ribbon::TipText(UINT_PTR id) {
  std::wstring head, body;
  int cmd = 0;
  if (id == 20000) { head = tr(L"File", L"文件"); body = tr(L"New, open, save, export, print, language and theme", L"新建、打开、保存、导出、打印、语言和主题"); }
  else if (id == 20001) {
    head = collapsed_ ? tr(L"Expand the Ribbon", L"展开功能区") : tr(L"Collapse the Ribbon", L"折叠功能区");
    head += L" (Ctrl+F1)";
  } else if (id >= 10000 && id < 10000 + quick_.size()) { head = quick_[id - 10000].tip; cmd = quick_[id - 10000].cmd; }
  else if (id >= 1 && id <= items_.size()) {
    Item& it = items_[id - 1];
    head = it.label.empty() ? it.tip : it.label;
    if (!it.label.empty() && it.tip != it.label) body = it.tip;
    cmd = it.cmd;
  } else {
    for (auto& it : items_)
      if (it.ctl && ((UINT_PTR)it.ctl == id || (UINT_PTR)GetWindow(it.ctl, GW_CHILD) == id)) { head = it.tip; cmd = it.cmd; }
  }
  std::wstring sc = Shortcut(cmd);
  if (!sc.empty() && head.find(sc) == std::wstring::npos && body.find(sc) == std::wstring::npos) head += L" (" + sc + L")";
  return body.empty() ? head : head + L"\n" + body;
}

// ------------------------------------------------------------------ painting

void Ribbon::PaintGlyph(HDC dc, const Item& it, RECT r, bool large, COLORREF col) {
  HFONT f = large ? bigIconFont_ : iconFont_;
  HFONT tmp = nullptr;
  if (it.flags & (RB_TEXT | RB_SYMBOL)) {
    tmp = CreateFontW(-MulDiv(large ? 16 : 11, dpi_, 72), 0, 0, 0, (it.flags & RB_BOLD) ? FW_BOLD : FW_NORMAL, (it.flags & RB_ITALIC) != 0,
                      (it.flags & RB_UNDER) != 0, (it.flags & RB_STRIKE) != 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                      (it.flags & RB_SYMBOL) ? L"Segoe UI Symbol" : L"Times New Roman");
    f = tmp;
  }
  auto bar = bars_.find(it.cmd);
  if (bar != bars_.end()) r.bottom -= MulDiv(large ? 6 : 4, dpi_, 96);
  HGDIOBJ of = SelectObject(dc, f);
  SetTextColor(dc, col);
  DrawTextW(dc, it.glyph.c_str(), -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
  SelectObject(dc, of);
  if (tmp) DeleteObject(tmp);
  if (bar != bars_.end()) {
    int cx = (r.left + r.right) / 2, hw = MulDiv(large ? 11 : 8, dpi_, 96);
    RECT br = {cx - hw, r.bottom - MulDiv(2, dpi_, 96), cx + hw, r.bottom + MulDiv(2, dpi_, 96)};
    FillSolid(dc, br, bar->second);
    if (bar->second == Pal().panel || bar->second == RGB(255, 255, 255)) FrameRect(dc, &br, CachedBrush(Pal().separator));
  }
}

void Ribbon::PaintItem(HDC dc, Item& it, int idx) {
  auto S = [&](int v) { return MulDiv(v, dpi_, 96); };
  const Palette& p = Pal();
  bool hasMenu = !it.menu.empty() || it.colorMenu || builders_.count(it.cmd);
  bool split = it.arrow.right > it.arrow.left;
  bool hotMain = hot_.t == H_ITEM && hot_.i == idx, hotArrow = hot_.t == H_ARROW && hot_.i == idx;
  bool down = (pressed_.t == H_ITEM || pressed_.t == H_ARROW) && pressed_.i == idx && (hotMain || hotArrow);
  bool chk = checked_.count(it.cmd) != 0 && it.cmd != 0, dis = disabled_.count(it.cmd) != 0;
  int rad = S(6);
  if (!dis && (hotMain || hotArrow || chk || down)) {
    COLORREF bg = down ? p.pressed : chk ? p.checked : p.hover;
    COLORREF bd = chk ? p.checkedBorder : bg;
    if (chk && (hotMain || hotArrow)) bg = Blend(p.checked, p.hover, 35);
    FillRound(dc, it.rc, rad, bg, bd);
    if (split) {
      RECT main = it.rc;
      if (it.kind == K_LARGE) main.bottom = it.arrow.top; else main.right = it.arrow.left;
      COLORREF hi = Blend(bg, p.panel, 45);
      // de-emphasise the part that is not hovered
      if (hotMain && !chk) { RECT a = it.arrow; InflateRect(&a, -S(1), -S(1)); FillSolid(dc, a, hi); }
      if (hotArrow && !chk) { RECT m = main; InflateRect(&m, -S(1), -S(1)); FillSolid(dc, m, hi); }
      HPEN pn = CreatePen(PS_SOLID, 1, p.separator);
      HGDIOBJ op = SelectObject(dc, pn);
      if (it.kind == K_LARGE) { MoveToEx(dc, it.rc.left + S(3), it.arrow.top, nullptr); LineTo(dc, it.rc.right - S(3), it.arrow.top); }
      else { MoveToEx(dc, it.arrow.left, it.rc.top + S(3), nullptr); LineTo(dc, it.arrow.left, it.rc.bottom - S(3)); }
      SelectObject(dc, op);
      DeleteObject(pn);
    }
  }
  COLORREF col = dis ? p.textDisabled : p.text;
  HGDIOBJ of = SelectObject(dc, textFont_);
  SetTextColor(dc, col);
  auto chevron = [&](RECT r) {
    SelectObject(dc, smallIcon_);
    DrawTextW(dc, L"\uE70D", -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, textFont_);
  };
  if (it.kind == K_LARGE) {
    RECT g = {it.rc.left, it.rc.top + S(4), it.rc.right, it.rc.top + S(38)};
    PaintGlyph(dc, it, g, true, col);
    std::wstring a, b;
    SplitLabel(it.label, a, b, S(58), [&](const std::wstring& s) { return TextW(textFont_, s); });
    int lh = S(15);
    RECT l1 = {it.rc.left + S(2), it.rc.top + S(40), it.rc.right - S(2), it.rc.top + S(40) + lh};
    SetTextColor(dc, col);
    int cw = hasMenu ? S(12) : 0;
    if (b.empty()) {
      int tw = TextW(textFont_, a);
      int x0 = (it.rc.left + it.rc.right - tw - cw) / 2;
      RECT t = {x0, l1.top, x0 + tw, l1.bottom};
      DrawTextW(dc, a.c_str(), -1, &t, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);
      if (hasMenu) chevron({t.right, t.top + S(1), t.right + cw, t.bottom + S(1)});
    } else {
      DrawTextW(dc, a.c_str(), -1, &l1, DT_CENTER | DT_SINGLELINE | DT_NOPREFIX);
      int tw = TextW(textFont_, b);
      int x0 = (it.rc.left + it.rc.right - tw - cw) / 2;
      RECT t = {x0, l1.bottom, x0 + tw, l1.bottom + lh};
      DrawTextW(dc, b.c_str(), -1, &t, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);
      if (hasMenu) chevron({t.right, t.top + S(1), t.right + cw, t.bottom + S(1)});
    }
  } else if (it.kind == K_SMALL) {
    RECT g = {it.rc.left + S(2), it.rc.top, it.rc.left + S(26), it.rc.bottom};
    PaintGlyph(dc, it, g, false, col);
    RECT t = {it.rc.left + S(28), it.rc.top, it.rc.right - (hasMenu ? S(14) : S(2)), it.rc.bottom};
    SetTextColor(dc, col);
    DrawTextW(dc, it.label.c_str(), -1, &t, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    if (hasMenu) chevron({it.rc.right - S(14), it.rc.top, it.rc.right, it.rc.bottom});
  } else if (it.kind == K_ICON) {
    RECT g = it.rc;
    if (hasMenu) g.right -= S(13);
    PaintGlyph(dc, it, g, false, col);
    if (hasMenu) chevron({it.rc.right - S(13), it.rc.top, it.rc.right, it.rc.bottom});
  }
  SelectObject(dc, of);
}

void Ribbon::Paint(HDC dc) {
  auto S = [&](int v) { return MulDiv(v, dpi_, 96); };
  const Palette& p = Pal();
  RECT cr;
  GetClientRect(hwnd_, &cr);
  FillSolid(dc, cr, p.ribbon);
  SetBkMode(dc, TRANSPARENT);
  int tabRow = S(30);
  COLORREF accent = AccentColor(accentKind_);
  // File button
  {
    bool hot = hot_.t == H_FILE;
    FillRound(dc, fileRc_, S(6), hot ? Blend(accent, RGB(255, 255, 255), 15) : accent, hot ? Blend(accent, RGB(255, 255, 255), 15) : accent);
    HGDIOBJ of = SelectObject(dc, tabFont_);
    SetTextColor(dc, IsDarkTheme() ? RGB(20, 20, 20) : RGB(255, 255, 255));
    RECT r = fileRc_;
    DrawTextW(dc, tr(L"File", L"文件"), -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, of);
  }
  // tabs
  HGDIOBJ of = SelectObject(dc, tabFont_);
  for (size_t i = 0; i < tabs_.size(); i++) {
    TabInfo& t = tabs_[i];
    bool sel = (int)i == curTab_ && !collapsed_;
    bool hot = hot_.t == H_TAB && hot_.i == (int)i;
    if (hot) {
      RECT h = {t.rc.left + S(2), t.rc.top + S(2), t.rc.right - S(2), t.rc.bottom - S(4)};
      FillRound(dc, h, S(6), p.hover, p.hover);
    }
    SetTextColor(dc, sel ? (IsDarkTheme() ? RGB(255, 255, 255) : accent) : p.text);
    RECT r = t.rc;
    r.bottom -= S(2);
    DrawTextW(dc, t.name.c_str(), -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if (sel) {
      int tw = TextW(tabFont_, t.name);
      int cx = (t.rc.left + t.rc.right) / 2;
      RECT u = {cx - tw / 2, t.rc.bottom - S(4), cx + tw / 2, t.rc.bottom - S(1)};
      FillRound(dc, u, S(3), accent, accent);
    }
  }
  SelectObject(dc, of);
  // quick access + collapse
  HGDIOBJ oi = SelectObject(dc, iconFont_);
  for (size_t i = 0; i < quick_.size(); i++) {
    QuickItem& q = quick_[i];
    bool hot = hot_.t == H_QUICK && hot_.i == (int)i;
    if (hot) FillRound(dc, q.rc, S(6), (pressed_ == hot_) ? p.pressed : p.hover, (pressed_ == hot_) ? p.pressed : p.hover);
    SetTextColor(dc, disabled_.count(q.cmd) ? p.textDisabled : p.text);
    RECT r = q.rc;
    DrawTextW(dc, q.glyph.c_str(), -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
  }
  if (hot_.t == H_COLLAPSE) FillRound(dc, collapseRc_, S(6), p.hover, p.hover);
  SetTextColor(dc, p.textDim);
  {
    RECT r = collapseRc_;
    DrawTextW(dc, collapsed_ ? L"\uE70D" : L"\uE70E", -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
  }
  SelectObject(dc, oi);
  if (collapsed_) {
    RECT l = {0, cr.bottom - 1, cr.right, cr.bottom};
    FillSolid(dc, l, p.panelBorder);
    return;
  }
  // panel
  RECT panel = {S(4), tabRow, cr.right - S(4), tabRow + S(98)};
  FillRound(dc, panel, S(10), p.panel, p.panelBorder);
  if (curTab_ >= (int)tabs_.size()) return;
  TabInfo& t = tabs_[curTab_];
  HPEN sep = CreatePen(PS_SOLID, 1, p.separator);
  HGDIOBJ osp = SelectObject(dc, sep);
  for (size_t k = 0; k < t.groups.size(); k++) {
    GroupInfo& g = groups_[t.groups[k]];
    if (g.collapsed) {
      bool hot = hot_.t == H_GROUP && hot_.i == t.groups[k];
      RECT r = {g.rc.left + S(2), g.rc.top + S(3), g.rc.right - S(2), g.rc.bottom - S(4)};
      if (hot) FillRound(dc, r, S(6), p.hover, p.hover);
      const wchar_t* gl = L"\uE712";
      for (int idx : g.items)
        if (!items_[idx].glyph.empty() && !(items_[idx].flags & (RB_TEXT | RB_SYMBOL))) { gl = items_[idx].glyph.c_str(); break; }
      HGDIOBJ o2 = SelectObject(dc, bigIconFont_);
      SetTextColor(dc, p.text);
      RECT gr = {r.left, r.top + S(4), r.right, r.top + S(38)};
      DrawTextW(dc, gl, -1, &gr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
      SelectObject(dc, textFont_);
      RECT lr = {r.left, r.top + S(42), r.right, r.top + S(58)};
      DrawTextW(dc, g.name.c_str(), -1, &lr, DT_CENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
      SelectObject(dc, smallIcon_);
      RECT ar = {r.left, r.top + S(58), r.right, r.top + S(72)};
      DrawTextW(dc, L"\uE70D", -1, &ar, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
      SelectObject(dc, o2);
    } else {
      HGDIOBJ o2 = SelectObject(dc, textFont_);
      SetTextColor(dc, p.textDim);
      RECT lr = {g.rc.left, g.rc.bottom - S(20), g.rc.right, g.rc.bottom - S(3)};
      DrawTextW(dc, g.name.c_str(), -1, &lr, DT_CENTER | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
      SelectObject(dc, o2);
    }
    if (k + 1 < t.groups.size()) {
      MoveToEx(dc, g.rc.right, g.rc.top + S(8), nullptr);
      LineTo(dc, g.rc.right, g.rc.bottom - S(8));
    }
  }
  SelectObject(dc, osp);
  DeleteObject(sep);
  for (size_t i = 0; i < items_.size(); i++)
    if (items_[i].visible && !items_[i].ctl) PaintItem(dc, items_[i], (int)i);
}

// ------------------------------------------------------------------ input

Ribbon::Hit Ribbon::HitTest(POINT pt) {
  Hit h;
  if (PtInRect(&fileRc_, pt)) return {H_FILE, 0};
  for (size_t i = 0; i < tabs_.size(); i++)
    if (PtInRect(&tabs_[i].rc, pt)) return {H_TAB, (int)i};
  for (size_t i = 0; i < quick_.size(); i++)
    if (PtInRect(&quick_[i].rc, pt)) return {H_QUICK, (int)i};
  if (PtInRect(&collapseRc_, pt)) return {H_COLLAPSE, 0};
  if (collapsed_) return h;
  for (size_t g = 0; g < groups_.size(); g++)
    if (groups_[g].collapsed && groups_[g].tab == curTab_ && PtInRect(&groups_[g].rc, pt)) return {H_GROUP, (int)g};
  for (size_t i = 0; i < items_.size(); i++) {
    Item& it = items_[i];
    if (!it.visible || it.ctl || !PtInRect(&it.rc, pt)) continue;
    if (disabled_.count(it.cmd)) return h;
    if (it.arrow.right > it.arrow.left && PtInRect(&it.arrow, pt)) return {H_ARROW, (int)i};
    bool hasMenu = !it.menu.empty() || it.colorMenu || builders_.count(it.cmd);
    if (hasMenu && !(it.flags & RB_SPLIT)) return {H_ARROW, (int)i};
    return {H_ITEM, (int)i};
  }
  return h;
}

void Ribbon::Command(int cmd) {
  if (!cmd) return;
  if (disabled_.count(cmd)) return;
  SendMessageW(parent_, WM_COMMAND, MAKEWPARAM(cmd, 0), 0);
}

int Ribbon::PopupMenu(HMENU m, int x, int y, bool rightAlign) {
  HWND h = hwnd_;
  int r = (int)TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTBUTTON | (rightAlign ? TPM_RIGHTALIGN : TPM_LEFTALIGN) | TPM_TOPALIGN, x, y, 0, h, nullptr);
  return IsWindow(h) ? r : 0;
}

void Ribbon::ShowFileMenu() {
  if (!fileMenu_) return;
  HMENU m = fileMenu_();
  if (!m) return;
  POINT pt = {fileRc_.left, fileRc_.bottom + MulDiv(2, dpi_, 96)};
  ClientToScreen(hwnd_, &pt);
  hot_ = {H_FILE, 0};
  InvalidateRect(hwnd_, nullptr, FALSE);
  int r = PopupMenu(m, pt.x, pt.y);
  DestroyMenu(m);
  hot_ = {};
  InvalidateRect(hwnd_, nullptr, FALSE);
  Command(r);
}

void Ribbon::OpenItemMenu(int idx) {
  Item it = items_[idx];  // copy: the command may change the ribbon
  HMENU m = CreatePopupMenu();
  if (it.colorMenu && it.color) {
    for (int k = 0; k < kSwatchCount; k++) AppendMenuW(m, MF_STRING, kSwatchBase + k, tr(kSwatches[k].en, kSwatches[k].zh));
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, it.pickCmd, tr(L"More Colors...", L"其他颜色..."));
  }
  auto b = builders_.find(it.cmd);
  if (b != builders_.end()) b->second(m);
  if (!it.menu.empty() && GetMenuItemCount(m) > 0) AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  for (auto& e : it.menu) {
    if (!e.cmd) AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    else AppendMenuW(m, MF_STRING | (checked_.count(e.cmd) ? MF_CHECKED : 0) | (disabled_.count(e.cmd) ? MF_GRAYED : 0), e.cmd, e.text.c_str());
  }
  if (it.colorMenu && !it.color && GetMenuItemCount(m) == 0) {
    DestroyMenu(m);
    Command(it.pickCmd);
    return;
  }
  if (it.colorMenu && !it.color) {
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, it.pickCmd, tr(L"More Colors...", L"其他颜色..."));
  }
  POINT pt = {it.rc.left, it.rc.bottom + MulDiv(1, dpi_, 96)};
  ClientToScreen(hwnd_, &pt);
  HWND self = hwnd_;
  int r = PopupMenu(m, pt.x, pt.y);
  DestroyMenu(m);
  if (!IsWindow(self)) return;
  hot_ = pressed_ = {};
  InvalidateRect(hwnd_, nullptr, FALSE);
  if (r >= kSwatchBase && r < kSwatchBase + kSwatchCount) {
    *it.color = kSwatches[r - kSwatchBase].c;
    SetColorBar(it.cmd, *it.color);
    Command(it.cmd);
    return;
  }
  Command(r);
}

void Ribbon::OpenGroupMenu(int gi) {
  GroupInfo& g = groups_[gi];
  HMENU m = CreatePopupMenu();
  for (int idx : g.items) {
    Item& it = items_[idx];
    if (it.ctl) continue;
    std::wstring text = it.label.empty() ? it.tip : it.label;
    UINT fl = MF_STRING | (checked_.count(it.cmd) ? MF_CHECKED : 0) | (disabled_.count(it.cmd) ? MF_GRAYED : 0);
    bool hasMenu = !it.menu.empty() || it.colorMenu || builders_.count(it.cmd);
    if (!hasMenu) { if (it.cmd) AppendMenuW(m, fl, it.cmd, text.c_str()); continue; }
    HMENU sub = CreatePopupMenu();
    if (it.cmd && ((it.flags & RB_SPLIT) || it.colorMenu)) {
      AppendMenuW(sub, fl, it.cmd, text.c_str());
      AppendMenuW(sub, MF_SEPARATOR, 0, nullptr);
    }
    if (it.colorMenu) AppendMenuW(sub, MF_STRING, it.pickCmd, tr(L"More Colors...", L"其他颜色..."));
    auto b = builders_.find(it.cmd);
    if (b != builders_.end()) b->second(sub);
    for (auto& e : it.menu) {
      if (!e.cmd) AppendMenuW(sub, MF_SEPARATOR, 0, nullptr);
      else AppendMenuW(sub, MF_STRING | (checked_.count(e.cmd) ? MF_CHECKED : 0), e.cmd, e.text.c_str());
    }
    AppendMenuW(m, MF_POPUP, (UINT_PTR)sub, text.c_str());
  }
  POINT pt = {g.rc.left, g.rc.bottom};
  ClientToScreen(hwnd_, &pt);
  HWND self = hwnd_;
  int r = PopupMenu(m, pt.x, pt.y);
  DestroyMenu(m);
  if (!IsWindow(self)) return;
  hot_ = {};
  InvalidateRect(hwnd_, nullptr, FALSE);
  Command(r);
}

void Ribbon::Click(const Hit& h) {
  switch (h.t) {
    case H_ITEM: Command(items_[h.i].cmd); break;
    case H_QUICK: Command(quick_[h.i].cmd); break;
    case H_COLLAPSE: SetCollapsed(!collapsed_); break;
    default: break;
  }
}

LRESULT CALLBACK Ribbon::Proc(HWND h, UINT m, WPARAM w, LPARAM l) {
  Ribbon* r = (Ribbon*)GetWindowLongPtrW(h, GWLP_USERDATA);
  if (m == WM_NCCREATE) {
    r = (Ribbon*)((CREATESTRUCTW*)l)->lpCreateParams;
    SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)r);
    r->hwnd_ = h;
  }
  if (!r) return DefWindowProcW(h, m, w, l);
  static const UINT selectTabMsg = RegisterWindowMessageW(L"QCOM-SmartDesk.SelectRibbonTab");  // automation / UI tests
  LRESULT mr = 0;
  if (ThemedMenuMessage(h, m, w, l, &mr)) return mr;
  if (m == selectTabMsg) { r->SelectTab((int)w); return (LRESULT)r->tabs_.size(); }
  switch (m) {
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(h, &ps);
      RECT cr;
      GetClientRect(h, &cr);
      if (cr.right > 0 && cr.bottom > 0) {
        HDC mdc = CreateCompatibleDC(dc);
        HBITMAP bmp = CreateCompatibleBitmap(dc, cr.right, cr.bottom);
        HGDIOBJ ob = SelectObject(mdc, bmp);
        r->Paint(mdc);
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
      Hit hit = r->HitTest(p);
      if (!(hit == r->hot_)) { r->hot_ = hit; InvalidateRect(h, nullptr, FALSE); }
      if (!r->tracking_) {
        TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, h, 0};
        TrackMouseEvent(&tme);
        r->tracking_ = true;
      }
      return 0;
    }
    case WM_MOUSELEAVE:
      r->tracking_ = false;
      r->hot_ = {};
      InvalidateRect(h, nullptr, FALSE);
      return 0;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
      POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
      Hit hit = r->HitTest(p);
      if (hit.t == H_FILE) { r->ShowFileMenu(); return 0; }
      if (hit.t == H_TAB) {
        if (m == WM_LBUTTONDBLCLK) { r->SetCollapsed(!r->collapsed_); return 0; }
        if (r->collapsed_) { r->curTab_ = hit.i; r->SetCollapsed(false); return 0; }
        r->SelectTab(hit.i);
        return 0;
      }
      if (hit.t == H_ARROW) { r->pressed_ = hit; InvalidateRect(h, nullptr, FALSE); r->OpenItemMenu(hit.i); return 0; }
      if (hit.t == H_GROUP) { r->OpenGroupMenu(hit.i); return 0; }
      r->pressed_ = hit;
      if (hit.t != H_NONE) SetCapture(h);
      InvalidateRect(h, nullptr, FALSE);
      return 0;
    }
    case WM_LBUTTONUP: {
      if (GetCapture() == h) ReleaseCapture();
      POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
      Hit hit = r->HitTest(p);
      Hit pr = r->pressed_;
      r->pressed_ = {};
      InvalidateRect(h, nullptr, FALSE);
      if (pr.t != H_NONE && hit == pr) r->Click(hit);
      return 0;
    }
    case WM_NOTIFY: {
      NMHDR* nm = (NMHDR*)l;
      if (nm->hwndFrom == r->tip_ && nm->code == TTN_GETDISPINFOW) {
        NMTTDISPINFOW* di = (NMTTDISPINFOW*)l;
        static std::wstring buf;
        buf = r->TipText(di->hdr.idFrom);
        di->lpszText = (LPWSTR)buf.c_str();
        return 0;
      }
      return SendMessageW(GetParent(h), m, w, l);
    }
    case WM_COMMAND:
      // On a mouse pick CBN_SELENDOK arrives before the combo has updated its selection and text, so a
      // handler reading them now would get the previous value; deliver it once the combo is done.
      if (l && HIWORD(w) == CBN_SELENDOK) { PostMessageW(GetParent(h), m, w, l); return 0; }
      return SendMessageW(GetParent(h), m, w, l);
    case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: case WM_CTLCOLORSTATIC: {
      if (!IsDarkTheme()) break;
      HDC dc = (HDC)w;
      SetTextColor(dc, Pal().inputText);
      SetBkColor(dc, Pal().input);
      return (LRESULT)CachedBrush(Pal().input);
    }
    case WM_DESTROY:
      SetWindowLongPtrW(h, GWLP_USERDATA, 0);
      for (HFONT* f : {&r->iconFont_, &r->bigIconFont_, &r->textFont_, &r->tabFont_, &r->smallIcon_})
        if (*f) { DeleteObject(*f); *f = nullptr; }
      r->hwnd_ = nullptr;
      return 0;
  }
  return DefWindowProcW(h, m, w, l);
}

}  // namespace qcsd
