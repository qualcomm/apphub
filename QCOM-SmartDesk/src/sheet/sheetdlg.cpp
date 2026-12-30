// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// In-memory dialog templates (see sheetdlg.h).
#include "sheetdlg.h"
#include "../common/app.h"
#include <commctrl.h>

namespace qcsd {

void Dlg::Control(const wchar_t* cls, int id, int x, int y, int w, int h, DWORD style, const std::wstring& text) {
  items_.push_back({cls, text, id, x, y, w, h, style | WS_CHILD | WS_VISIBLE});
}
void Dlg::Label(int x, int y, int w, int h, const std::wstring& text, int id, DWORD extra) { Control(L"STATIC", id, x, y, w, h, SS_LEFT | extra, text); }
void Dlg::Edit(int id, int x, int y, int w, int h, const std::wstring& text, DWORD extra) {
  Control(L"EDIT", id, x, y, w, h, WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL | extra, text);
}
void Dlg::Combo(int id, int x, int y, int w, int h, bool editable) {
  Control(L"COMBOBOX", id, x, y, w, h, WS_TABSTOP | WS_VSCROLL | (editable ? CBS_DROPDOWN | CBS_AUTOHSCROLL : CBS_DROPDOWNLIST));
}
void Dlg::Check(int id, int x, int y, int w, int h, const std::wstring& text) { Control(L"BUTTON", id, x, y, w, h, BS_AUTOCHECKBOX | WS_TABSTOP, text); }
void Dlg::Radio(int id, int x, int y, int w, int h, const std::wstring& text, bool first) {
  Control(L"BUTTON", id, x, y, w, h, BS_AUTORADIOBUTTON | (first ? WS_GROUP | WS_TABSTOP : 0), text);
}
void Dlg::Button(int id, int x, int y, int w, int h, const std::wstring& text, bool def) {
  Control(L"BUTTON", id, x, y, w, h, (def ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON) | WS_TABSTOP, text);
}
void Dlg::List(int id, int x, int y, int w, int h, DWORD extra) {
  Control(L"LISTBOX", id, x, y, w, h, WS_BORDER | WS_VSCROLL | WS_TABSTOP | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | extra);
}
void Dlg::Group(int x, int y, int w, int h, const std::wstring& text) { Control(L"BUTTON", -1, x, y, w, h, BS_GROUPBOX, text); }
void Dlg::OkCancel() {
  Button(IDOK, w_ - 110, h_ - 21, 50, 14, tr(L"OK", L"确定"), true);
  Button(IDCANCEL, w_ - 56, h_ - 21, 50, 14, tr(L"Cancel", L"取消"));
}

std::vector<WORD> Dlg::Build() {
  std::vector<WORD> t;
  auto dw = [&](DWORD v) { t.push_back(LOWORD(v)); t.push_back(HIWORD(v)); };
  auto str = [&](const std::wstring& s) { for (wchar_t c : s) t.push_back(c); t.push_back(0); };
  auto align = [&]() { if (t.size() % 2) t.push_back(0); };
  DWORD style = DS_SETFONT | DS_MODALFRAME | DS_CENTER | WS_POPUP | WS_CAPTION | WS_SYSMENU;
  dw(style);
  dw(0);  // ex style
  t.push_back((WORD)items_.size());
  t.push_back(0); t.push_back(0);
  t.push_back((WORD)w_); t.push_back((WORD)h_);
  t.push_back(0);  // menu
  t.push_back(0);  // class
  str(title_);
  t.push_back(9);
  str(L"Segoe UI");
  for (auto& it : items_) {
    align();
    dw(it.style);
    dw(0);
    t.push_back((WORD)it.x); t.push_back((WORD)it.y); t.push_back((WORD)it.w); t.push_back((WORD)it.h);
    t.push_back((WORD)it.id);
    str(it.cls);
    str(it.text);
    t.push_back(0);  // no creation data
  }
  return t;
}

INT_PTR CALLBACK Dlg::Proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  Dlg* d = (Dlg*)GetWindowLongPtrW(h, DWLP_USER);
  switch (m) {
    case WM_INITDIALOG:
      d = (Dlg*)lp;
      SetWindowLongPtrW(h, DWLP_USER, (LONG_PTR)d);
      if (d->onInit) d->onInit(h);
      return TRUE;
    case WM_COMMAND: {
      if (!d) break;
      int id = LOWORD(wp), code = HIWORD(wp);
      if (d->onCommand && d->onCommand(h, id, code)) return TRUE;
      if (id == IDOK) {
        if (d->onOk && !d->onOk(h)) return TRUE;
        if (d->modeless_) DestroyWindow(h); else EndDialog(h, IDOK);
        return TRUE;
      }
      if (id == IDCANCEL) { if (d->modeless_) DestroyWindow(h); else EndDialog(h, IDCANCEL); return TRUE; }
      break;
    }
    case WM_NOTIFY:
      if (d && d->onNotify) d->onNotify(h, (NMHDR*)lp);
      break;
    case WM_CLOSE:
      if (d && d->modeless_) { DestroyWindow(h); return TRUE; }
      break;
    case WM_DESTROY:
      if (d && d->modeless_ && d->onDestroy) d->onDestroy(h);
      break;
  }
  return FALSE;
}

INT_PTR Dlg::Run(HWND owner) {
  modeless_ = false;
  std::vector<WORD> t = Build();
  return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), (LPCDLGTEMPLATEW)t.data(), owner, Proc, (LPARAM)this);
}

HWND Dlg::Modeless(HWND owner) {
  modeless_ = true;
  std::vector<WORD> t = Build();
  HWND h = CreateDialogIndirectParamW(GetModuleHandleW(nullptr), (LPCDLGTEMPLATEW)t.data(), owner, Proc, (LPARAM)this);
  if (h) { SetModeless(h); ShowWindow(h, SW_SHOW); }
  return h;
}

std::wstring Dlg::Text(HWND dlg, int id) {
  HWND c = GetDlgItem(dlg, id);
  int n = GetWindowTextLengthW(c);
  std::wstring s(n + 1, 0);
  GetWindowTextW(c, &s[0], n + 1);
  s.resize(n);
  return s;
}
void Dlg::SetText(HWND dlg, int id, const std::wstring& t) { SetDlgItemTextW(dlg, id, t.c_str()); }
bool Dlg::Checked(HWND dlg, int id) { return IsDlgButtonChecked(dlg, id) == BST_CHECKED; }
void Dlg::SetCheck(HWND dlg, int id, bool on) { CheckDlgButton(dlg, id, on ? BST_CHECKED : BST_UNCHECKED); }
void Dlg::ComboAdd(HWND dlg, int id, const std::wstring& t) { SendDlgItemMessageW(dlg, id, CB_ADDSTRING, 0, (LPARAM)t.c_str()); }
int Dlg::ComboSel(HWND dlg, int id) { return (int)SendDlgItemMessageW(dlg, id, CB_GETCURSEL, 0, 0); }
void Dlg::SetComboSel(HWND dlg, int id, int i) { SendDlgItemMessageW(dlg, id, CB_SETCURSEL, i, 0); }

}  // namespace qcsd
