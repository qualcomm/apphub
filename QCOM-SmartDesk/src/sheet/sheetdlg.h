// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// Small builder for dialogs created from an in-memory template (no resource script needed).
// Coordinates are dialog units. Used by the Sheet module's dialogs.
#pragma once
#include "../common/util.h"
#include <functional>

namespace qcsd {

class Dlg {
 public:
  Dlg(const std::wstring& title, int w, int h) : title_(title), w_(w), h_(h) {}
  void Label(int x, int y, int w, int h, const std::wstring& text, int id = -1, DWORD extra = 0);
  void Edit(int id, int x, int y, int w, int h, const std::wstring& text = L"", DWORD extra = 0);
  void Combo(int id, int x, int y, int w, int h, bool editable = false);
  void Check(int id, int x, int y, int w, int h, const std::wstring& text);
  void Radio(int id, int x, int y, int w, int h, const std::wstring& text, bool firstInGroup = false);
  void Button(int id, int x, int y, int w, int h, const std::wstring& text, bool isDefault = false);
  void List(int id, int x, int y, int w, int h, DWORD extra = 0);
  void Group(int x, int y, int w, int h, const std::wstring& text);
  void OkCancel();  // OK / Cancel at the bottom right
  void Control(const wchar_t* cls, int id, int x, int y, int w, int h, DWORD style, const std::wstring& text = L"");

  std::function<void(HWND)> onInit;
  // Return true when handled. For IDOK: return false from onOk to keep the dialog open.
  std::function<bool(HWND, int id, int code)> onCommand;
  std::function<bool(HWND)> onOk;
  std::function<void(HWND, NMHDR*)> onNotify;
  std::function<void(HWND)> onDestroy;   // modeless: called before the window is destroyed

  INT_PTR Run(HWND owner);    // modal: IDOK / IDCANCEL
  HWND Modeless(HWND owner);  // the Dlg object must outlive the window

  // helpers
  static std::wstring Text(HWND dlg, int id);
  static void SetText(HWND dlg, int id, const std::wstring& t);
  static bool Checked(HWND dlg, int id);
  static void SetCheck(HWND dlg, int id, bool on);
  static void ComboAdd(HWND dlg, int id, const std::wstring& t);
  static int ComboSel(HWND dlg, int id);
  static void SetComboSel(HWND dlg, int id, int i);

 private:
  struct Item { std::wstring cls, text; int id, x, y, w, h; DWORD style; };
  std::vector<Item> items_;
  std::wstring title_;
  int w_, h_;
  bool modeless_ = false;
  std::vector<WORD> Build();
  static INT_PTR CALLBACK Proc(HWND, UINT, WPARAM, LPARAM);
};

}  // namespace qcsd
