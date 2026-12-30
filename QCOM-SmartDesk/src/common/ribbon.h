// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// Ribbon command bar: a "File" button, tabs, labelled groups of large / small / icon buttons,
// combo boxes and edits, drawn with the Segoe Fluent Icons / Segoe MDL2 Assets glyph font.
// DPI aware, theme aware (theme.h), collapsible (Ctrl+F1 or double-click a tab).
//
// Every button sends WM_COMMAND(cmd) to the ribbon's parent (the module's top-level window),
// exactly like a menu item; combo/edit notifications (CBN_*, EN_*) are forwarded unchanged.
// Tooltips show the label, the tip and the keyboard shortcut found in the window's
// accelerator table (SetWindowAccel), so tips need not repeat the shortcut.
//
// Building (normally in the module's Create(), on Frame::rb):
//   rb.Tab(tr(L"Home", L"开始"));                         // following groups go to this tab
//   rb.Group(tr(L"Clipboard", L"剪贴板"));                  // following items go to this group
//   rb.Large(CMD_PASTE, L"\uE77F", tr(L"Paste", L"粘贴"));   // icon above label, full height
//   rb.Small(CMD_CUT, L"\uE8C6", tr(L"Cut", L"剪切"));       // icon + label, stacked 3 per column
//   rb.Icon(W_BOLD, L"B", tr(L"Bold", L"加粗"), RB_TEXT | RB_BOLD);  // icon only, laid out in a row
//   rb.Row();                                             // next Icon/Combo/Edit starts a new row
//   HWND c = rb.Combo(W_FONT, 150, true, tr(L"Font", L"字体"));
//   rb.Large(0, L"\uE7C3", tr(L"Size", L"纸张大小"), nullptr, 0, {{W_A4, L"A4"}, {0, L""}, {W_A5, L"A5"}});  // drop-down menu
//   rb.Large(CMD_PASTE, L"\uE77F", tr(L"Paste", L"粘贴"), nullptr, RB_SPLIT, {{W_PASTE_TEXT, ...}});         // split button
//   rb.ColorSplit(W_COLOR, W_COLOR_PICK, L"\uE8D3", tr(L"Font Color", L"字体颜色"), &fontColor);       // colour bar + swatches
// Layout rules inside a group: Large items take a whole column; Small items each take a row of
// the current 3-row column; Icon / Combo / Edit items flow left-to-right in the current row
// (Row() breaks the row, Column() starts a new column). Columns with fewer rows are centred.
// State: SetChecked / SetEnabled / SetColorBar address every item with that command id
// (also the check marks of drop-down menu entries).
#pragma once
#include "util.h"
#include <functional>
#include <map>
#include <set>

namespace qcsd {

enum RbFlags {
  RB_TEXT = 1,      // glyph is plain text drawn in a serif font (B, I, U, x², ...)
  RB_BOLD = 2, RB_ITALIC = 4, RB_UNDER = 8, RB_STRIKE = 16,
  RB_SPLIT = 32,    // with a menu: main part runs cmd, the arrow opens the menu
  RB_SYMBOL = 64,   // glyph is a Unicode symbol drawn in Segoe UI Symbol (arrows, shapes)
};

struct RbMenuItem { int cmd; std::wstring text; };  // cmd 0 = separator
using RbMenu = std::vector<RbMenuItem>;

class Ribbon {
 public:
  Ribbon() = default;
  Ribbon(const Ribbon&) = delete;
  Ribbon& operator=(const Ribbon&) = delete;
  ~Ribbon() { if (hwnd_ && IsWindow(hwnd_)) DestroyWindow(hwnd_); }
  HWND Create(HWND parent, int accentKind);  // accentKind: 1 writer, 2 sheet, 3 slides, 4 pdf
  HWND hwnd() const { return hwnd_; }

  // ---- building ----
  int Tab(const wchar_t* name);
  void Group(const wchar_t* name);
  void Large(int cmd, const wchar_t* glyph, const wchar_t* label, const wchar_t* tip = nullptr, int flags = 0, RbMenu menu = {});
  void Small(int cmd, const wchar_t* glyph, const wchar_t* label, const wchar_t* tip = nullptr, int flags = 0, RbMenu menu = {});
  void Icon(int cmd, const wchar_t* glyph, const wchar_t* tip, int flags = 0, RbMenu menu = {});
  // Split button with a colour bar under the glyph: the main part sends cmd, the arrow opens a
  // swatch menu (choosing a swatch stores it in *color, updates the bar and sends cmd) plus
  // "More Colors..." (sends pickCmd) and any extra entries. color == nullptr: the arrow sends pickCmd.
  void ColorSplit(int cmd, int pickCmd, const wchar_t* glyph, const wchar_t* tip, COLORREF* color, RbMenu extra = {});
  HWND Combo(int cmd, int width, bool editable, const wchar_t* tip);
  HWND Edit(int cmd, int width, const wchar_t* tip);
  void Row();
  void Column();
  // Rebuilds a drop-down's entries when it is opened (dynamic menus).
  void SetMenuBuilder(int cmd, std::function<void(HMENU)> fill);
  // Quick-access buttons at the right of the tab row (Save / Undo / Redo ...).
  void Quick(int cmd, const wchar_t* glyph, const wchar_t* tip);
  // The File button's menu (built on every click).
  void SetFileMenu(std::function<HMENU()> build) { fileMenu_ = std::move(build); }

  // ---- state ----
  void SetChecked(int cmd, bool on);
  bool IsChecked(int cmd) const { return checked_.count(cmd) != 0; }
  void SetEnabled(int cmd, bool on);
  void SetColorBar(int cmd, COLORREF c);
  void SelectTab(int index);
  int CurrentTab() const { return curTab_; }
  void SetCollapsed(bool c);
  bool Collapsed() const { return collapsed_; }
  void ShowFileMenu();
  void OnThemeChanged();
  void SetDpi(int dpi);
  int MinWidth();         // narrowest width at which the tab row (tabs + quick-access buttons) is not clipped
  int Layout(int width);  // positions items for the width, returns the ribbon height
  int Height() const;
  std::function<void()> onHeightChanged;  // set by Frame: relayout the parent window

  // Shows a popup menu at screen point (x, y) owned by the ribbon (glyphs + theme), returns the chosen id.
  int PopupMenu(HMENU m, int x, int y, bool rightAlign = false);

 private:
  enum Kind { K_LARGE, K_SMALL, K_ICON, K_COMBO, K_EDIT };
  struct Item {
    Kind kind;
    int cmd = 0, flags = 0, tab = 0, group = 0, pickCmd = 0;
    std::wstring glyph, label, tip;
    RbMenu menu;
    bool newRow = false, newCol = false, colorMenu = false;
    COLORREF* color = nullptr;
    HWND ctl = nullptr;
    int ctlW = 0;
    RECT rc = {}, arrow = {};
    bool visible = false;
  };
  struct GroupInfo { std::wstring name; int tab; RECT rc = {}; bool collapsed = false; int fullW = 0; std::vector<int> items; };
  struct TabInfo { std::wstring name; RECT rc = {}; std::vector<int> groups; };
  struct QuickItem { int cmd; std::wstring glyph, tip; RECT rc; };
  enum HitType { H_NONE, H_FILE, H_TAB, H_ITEM, H_ARROW, H_GROUP, H_QUICK, H_COLLAPSE };
  struct Hit { HitType t = H_NONE; int i = -1; bool operator==(const Hit& o) const { return t == o.t && i == o.i; } };

  void Add(Kind k, int cmd, const wchar_t* glyph, const wchar_t* label, const wchar_t* tip, int flags, RbMenu menu);
  void Fonts();
  int TextW(HFONT f, const std::wstring& s);
  int MeasureItem(Item& it);
  int LayoutGroup(GroupInfo& g, int x, bool place);
  void Paint(HDC dc);
  void PaintItem(HDC dc, Item& it, int idx);
  void PaintGlyph(HDC dc, const Item& it, RECT r, bool large, COLORREF col);
  Hit HitTest(POINT p);
  void Click(const Hit& h);
  void OpenItemMenu(int idx);
  void OpenGroupMenu(int g);
  void Command(int cmd);
  std::wstring TipText(UINT_PTR id);
  std::wstring Shortcut(int cmd);
  void ThemeControls();
  void SyncTools();
  static LRESULT CALLBACK Proc(HWND, UINT, WPARAM, LPARAM);

  HWND hwnd_ = nullptr, parent_ = nullptr, tip_ = nullptr;
  int dpi_ = 96, accentKind_ = 0, curTab_ = 0, width_ = 0;
  bool collapsed_ = false, tracking_ = false;
  std::vector<Item> items_;
  std::vector<GroupInfo> groups_;
  std::vector<TabInfo> tabs_;
  std::vector<QuickItem> quick_;
  std::map<int, std::function<void(HMENU)>> builders_;
  std::set<int> checked_, disabled_;
  std::map<int, COLORREF> bars_;
  std::function<HMENU()> fileMenu_;
  RECT fileRc_ = {}, collapseRc_ = {};
  Hit hot_, pressed_;
  bool pendingRow_ = false, pendingCol_ = false;
  HFONT iconFont_ = nullptr, bigIconFont_ = nullptr, textFont_ = nullptr, tabFont_ = nullptr, smallIcon_ = nullptr;
  int tipCount_ = 0;
};

// Glyph shown next to a command id in themed popup menus (File menu, drop-downs).
void SetMenuGlyph(int cmd, const wchar_t* glyph);
// Themed (owner-drawn, light/dark) popup menus for any TrackPopupMenu owner window: call first
// in the owner's window procedure:  LRESULT r; if (ThemedMenuMessage(h, m, w, l, &r)) return r;
// (the Ribbon, Frame-managed module windows and the start page already do).
bool ThemedMenuMessage(HWND h, UINT m, WPARAM w, LPARAM l, LRESULT* result);
const wchar_t* IconFontName();

}  // namespace qcsd
