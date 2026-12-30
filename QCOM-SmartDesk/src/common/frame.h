// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// Shared module window chrome ("Frame"): document tab strip + Ribbon at the top, themed
// status bar class, light/dark theme handling, DPI changes, in-app language switching with
// restart, and tabbed documents (every document stays a top-level window; switching
// a tab moves the target window to the current placement, shows it and hides the current one).
//
// Module usage (one Frame per document window, a member of the module's window struct):
//   hwnd = CreateWindowExW(...);
//   frame.Create(hwnd, DocKind::Writer, headless);   // subclasses hwnd, creates tab strip + ribbon
//   frame.confirmClose = [this] { return ConfirmClose(); };   // save prompt (restart / close tabs)
//   frame.docPath = [this] { return path; };                   // file to reopen after a restart
//   frame.fileMenu = [] { return BuildFileMenu(true); };       // optional: module File menu
//   Ribbon& rb = frame.rb;  rb.Tab(...); rb.Group(...); rb.Large(...);   // see ribbon.h
//   frame.AddViewGroup();                       // optional: common "Window" group (theme, tabs, start page)
//   status = CreateWindowExW(0, QCSD_STATUSCLASS, ...);          // themed status bar (SB_SETPARTS/SB_SETTEXTW/SB_GETTEXTW)
// In the module's WM_SIZE layout:  int top = frame.Layout(clientWidth);  // content starts at y = top
// Instead of ShowWindow(h, SW_SHOWMAXIMIZED) for a new document window: ShowDocWindow(h);
// The Frame handles CMD_LANG_*, CMD_THEME_*, CMD_TABS_TOGGLE, CMD_RIBBON_TOGGLE, CMD_FILE_MENU,
// CMD_NEXT_DOC / CMD_PREV_DOC before the module's window procedure sees them.
// Document tab titles come from the window title: "* Name - QCOM-SmartDesk Writer" => "Name" + dirty dot.
#pragma once
#include "app.h"
#include "ribbon.h"
#include <functional>

#define QCSD_STATUSCLASS L"QCSDStatusBar"

namespace qcsd {

struct PageSource;
struct PageSetupInfo;

class Frame {
 public:
  Frame() = default;
  Frame(const Frame&) = delete;
  Frame& operator=(const Frame&) = delete;
  ~Frame();

  Ribbon rb;
  std::function<bool()> confirmClose;      // ask to save; false = cancelled
  std::function<std::wstring()> docPath;   // current file ("" = untitled)
  std::function<HMENU()> fileMenu;         // File button menu; shell items (language, theme...) are appended
  bool eraseBackground = true;             // fill uncovered client area with the chrome colour
  // Optional service hooks (services.h): AutoSave / recovery / templates / print preview / page setup.
  std::function<bool(const std::wstring&)> saveCopy;      // write the document in its native format, state unchanged
  std::function<void(const std::wstring&, bool)> adopt;   // set document path ("" = untitled) + modified flag after loading a copy
  std::function<PageSource*()> pages;                     // new paginator for print preview (Frame deletes it)
  std::function<bool(PageSetupInfo&, bool apply)> pageSetup;  // apply=false: read current page setup; true: apply it

  void Create(HWND top, DocKind kind, bool headless);
  int Layout(int width);  // places tab strip + ribbon, returns their height
  void AddViewGroup();    // "Window" group on the current ribbon tab
  HWND hwnd() const { return top_; }
  HWND tabStrip() const { return tabs_; }
  DocKind kind() const { return kind_; }
  bool Dirty() const;
  std::wstring TabTitle() const;

 private:
  static LRESULT CALLBACK Subclass(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
  void OnDestroy();
  HWND top_ = nullptr, tabs_ = nullptr;
  DocKind kind_ = DocKind::Unknown;
  bool headless_ = true;
  std::wstring lastTitle_;
};

// ---- documents / tabs ----
void ShowDocWindow(HWND h);           // show a newly created document window (tab or maximized)
void ActivateDoc(HWND h);             // switch to that document (tab switch or bring to front)
std::vector<HWND> DocWindows();       // all open document windows, in tab order
bool TabsEnabled();                   // "Tabs" setting (default on)
void SetTabsEnabled(bool on, HWND keep = nullptr);  // keep: the document that stays visible

// ---- shell commands (also used by the start page) ----
bool HandleShellCommand(HWND owner, int id);  // returns true when id was a shell command
void AppendShellMenu(HMENU m);                // Language / Theme / Tabs submenus + Start page + About
int GetLanguageSetting();                     // 0 follow Windows, 1 Chinese, 2 English
void ApplyLanguageSetting();                  // at startup, before any UI text is created
void ChangeLanguage(HWND owner, int setting); // persists, offers to restart now
bool RestartApp(HWND owner);                  // confirm-save all, relaunch with open files, exit
bool IsRestartMessage(const MSG& msg);        // RunLoop: thread message posted by ChangeLanguage
Frame* FrameOf(HWND h);                       // Frame of an open document window (nullptr if none)

}  // namespace qcsd
