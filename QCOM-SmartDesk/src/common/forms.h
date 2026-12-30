// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// Tiny modal form helper for the shared dialogs (Options, Recovery, Templates, Print, Page Setup).
// Controls are placed in 96-DPI units and scaled to the owner's DPI.
//   Form f(owner, title, 420, 300);
//   HWND e = f.Add(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, 10, 10, 200, 24, 100, WS_EX_CLIENTEDGE);
//   f.onCommand = [&](int id, int code) { if (id == IDOK) { ...; f.End(IDOK); } };
//   if (f.Run() == IDOK) ...
#pragma once
#include "util.h"
#include "theme.h"
#include <commctrl.h>
#include <functional>
#include <map>

namespace qcsd {

class Form {
 public:
  Form(HWND owner, const std::wstring& title, int w, int h, DWORD extraStyle = 0) : owner_(owner) {
    static bool reg = false;
    if (!reg) {
      WNDCLASSW wc = {0};
      wc.lpfnWndProc = Proc;
      wc.hInstance = GetModuleHandleW(nullptr);
      wc.lpszClassName = L"QCSDForm";
      wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
      wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
      wc.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(101));
      RegisterClassW(&wc);
      reg = true;
    }
    dpi_ = Dpi(owner);
    RECT orc, work;
    HMONITOR mon = MonitorFromWindow(owner ? owner : GetDesktopWindow(), MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = {sizeof(mi)};
    if (GetMonitorInfoW(mon, &mi)) work = mi.rcWork;
    else SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    if (owner && IsWindowVisible(owner) && !IsIconic(owner)) GetWindowRect(owner, &orc);
    else orc = work;
    DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN | extraStyle;
    // A form larger than the monitor's work area is scaled down as a whole (controls and font) so that
    // every control stays reachable; resizable forms are only clamped (they lay out their own content).
    auto frameSize = [&](int sw_, int sh_, int* W, int* H) {
      RECT r = {0, 0, sw_, sh_};
      AdjustWindowRectEx(&r, style, FALSE, WS_EX_DLGMODALFRAME);
      *W = r.right - r.left;
      *H = r.bottom - r.top;
    };
    int W, H;
    frameSize(S(w), S(h), &W, &H);
    int aw = work.right - work.left, ah = work.bottom - work.top;
    if (!(style & WS_THICKFRAME) && (W > aw || H > ah)) {
      int d = dpi_;
      while (d > 48 && (W > aw || H > ah)) {
        d = d * 15 / 16;
        dpi_ = d;
        frameSize(S(w), S(h), &W, &H);
      }
    }
    W = std::min(W, aw);
    H = std::min(H, ah);
    int px = std::max<int>(work.left, std::min<int>((orc.left + orc.right - W) / 2, work.right - W));
    int py = std::max<int>(work.top, std::min<int>((orc.top + orc.bottom - H) / 2, work.bottom - H));
    hwnd = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT, L"QCSDForm", title.c_str(), style, px, py, W, H, owner, nullptr,
                           GetModuleHandleW(nullptr), nullptr);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)this);
    font_ = UiFont(dpi_);
    ApplyDarkTitleBar(hwnd);
  }
  ~Form() {
    if (IsWindow(hwnd)) DestroyWindow(hwnd);
    if (font_) DeleteObject(font_);
  }
  int S(int v) const { return MulDiv(v, dpi_, 96); }
  HWND Add(const wchar_t* cls, const std::wstring& text, DWORD style, int x, int y, int w, int h, int id = 0, DWORD ex = 0) {
    HWND c = CreateWindowExW(ex, cls, text.c_str(), WS_CHILD | WS_VISIBLE | style, S(x), S(y), S(w), S(h), hwnd, (HMENU)(INT_PTR)id,
                             GetModuleHandleW(nullptr), nullptr);
    SendMessageW(c, WM_SETFONT, (WPARAM)font_, TRUE);
    if (id) ctl[id] = c;
    return c;
  }
  HWND Label(const std::wstring& t, int x, int y, int w, int h = 20, int id = 0) { return Add(L"STATIC", t, SS_LEFT | SS_NOPREFIX, x, y, w, h, id); }
  HWND Button(const std::wstring& t, int x, int y, int w, int h, int id, bool def = false) {
    return Add(L"BUTTON", t, WS_TABSTOP | (def ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON), x, y, w, h, id);
  }
  HWND Check(const std::wstring& t, int x, int y, int w, int id, bool on) {
    HWND c = Add(L"BUTTON", t, WS_TABSTOP | BS_AUTOCHECKBOX, x, y, w, 22, id);
    SendMessageW(c, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
    return c;
  }
  HWND Radio(const std::wstring& t, int x, int y, int w, int id, bool on, bool group = false) {
    HWND c = Add(L"BUTTON", t, WS_TABSTOP | BS_AUTORADIOBUTTON | (group ? WS_GROUP : 0), x, y, w, 22, id);
    SendMessageW(c, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
    return c;
  }
  HWND Combo(int x, int y, int w, int id, const std::vector<std::wstring>& items, int sel, bool editable = false) {
    HWND c = Add(L"COMBOBOX", L"", WS_TABSTOP | WS_VSCROLL | (editable ? CBS_DROPDOWN : CBS_DROPDOWNLIST), x, y, w, 300, id);
    for (auto& s : items) SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)s.c_str());
    SendMessageW(c, CB_SETCURSEL, sel, 0);
    return c;
  }
  HWND Edit(const std::wstring& t, int x, int y, int w, int id, DWORD style = ES_AUTOHSCROLL) {
    return Add(L"EDIT", t, WS_TABSTOP | style, x, y, w, 24, id, WS_EX_CLIENTEDGE);
  }
  HWND Group(const std::wstring& t, int x, int y, int w, int h) { return Add(L"BUTTON", t, BS_GROUPBOX, x, y, w, h); }
  bool Checked(int id) { return SendMessageW(ctl[id], BM_GETCHECK, 0, 0) == BST_CHECKED; }
  int Sel(int id) { return (int)SendMessageW(ctl[id], CB_GETCURSEL, 0, 0); }
  std::wstring Text(int id) {
    HWND c = ctl[id];
    int n = GetWindowTextLengthW(c);
    std::wstring s(n + 1, 0);
    GetWindowTextW(c, &s[0], n + 1);
    s.resize(n);
    return s;
  }
  void SetText(int id, const std::wstring& t) { SetWindowTextW(ctl[id], t.c_str()); }
  void Enable(int id, bool on) { EnableWindow(ctl[id], on); }
  void End(int result) { result_ = result; done_ = true; }
  int Run(HWND focus = nullptr) {
    if (owner_) EnableWindow(owner_, FALSE);
    ShowWindow(hwnd, SW_SHOW);
    if (onShow) onShow();
    if (focus) SetFocus(focus);
    MSG msg;
    while (!done_ && GetMessageW(&msg, nullptr, 0, 0) > 0) {
      if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE && (msg.hwnd == hwnd || IsChild(hwnd, msg.hwnd))) {
        bool dropped = false;
        for (auto& kv : ctl) {
          wchar_t cls[32];
          GetClassNameW(kv.second, cls, 32);
          if (!_wcsicmp(cls, L"COMBOBOX") && SendMessageW(kv.second, CB_GETDROPPEDSTATE, 0, 0)) dropped = true;
        }
        if (!dropped) { Command(IDCANCEL, 0); continue; }
      }
      if (onMessage && onMessage(msg)) continue;
      if (!IsDialogMessageW(hwnd, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    if (msg.message == WM_QUIT) PostQuitMessage((int)msg.wParam);
    if (owner_) { EnableWindow(owner_, TRUE); SetActiveWindow(owner_); }
    ShowWindow(hwnd, SW_HIDE);
    return result_;
  }
  HWND hwnd = nullptr;
  std::map<int, HWND> ctl;
  std::function<void(int id, int code)> onCommand;           // default: IDOK / IDCANCEL end the form
  std::function<LRESULT(UINT, WPARAM, LPARAM, bool*)> onProc;  // extra messages (handled = true to consume)
  std::function<bool(MSG&)> onMessage;                        // pre-translate hook in the modal loop
  std::function<void()> onShow;

 private:
  void Command(int id, int code) {
    if (onCommand) onCommand(id, code);
    else if (id == IDOK || id == IDCANCEL) End(id);
    if (!onCommand) return;
    if (id == IDCANCEL && !done_) End(IDCANCEL);
  }
  static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    Form* f = (Form*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (f && f->onProc) {
      bool handled = false;
      LRESULT r = f->onProc(m, w, l, &handled);
      if (handled) return r;
    }
    switch (m) {
      case WM_COMMAND: if (f) f->Command(LOWORD(w), HIWORD(w)); return 0;
      case WM_CLOSE: if (f) f->Command(IDCANCEL, 0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
  }
  HWND owner_ = nullptr;
  HFONT font_ = nullptr;
  int dpi_ = 96, result_ = IDCANCEL;
  bool done_ = false;
};

}  // namespace qcsd
