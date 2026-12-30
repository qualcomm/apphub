// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// Light / dark application theme. Only the application chrome (ribbon, tab strips, status
// bar, panels around the document) follows the theme; document canvases stay light.
//
//   if (IsDarkTheme()) ...;  const Palette& p = Pal();  FillSolid(dc, rc, p.chrome);
//   SetThemeMode(ThemeMode::Dark);   // persists and repaints every QCOM-SmartDesk window
// Top-level windows receive ThemeChangedMsg() (registered message) when the theme changes;
// Frame (frame.h) handles it for the module windows.
#pragma once
#include "util.h"

namespace qcsd {

enum class ThemeMode { System = 0, Light = 1, Dark = 2 };

struct Palette {
  COLORREF chrome;       // window background behind tab strip / around panels
  COLORREF ribbon;       // ribbon tab row
  COLORREF panel;        // ribbon command panel (card)
  COLORREF panelBorder;
  COLORREF text, textDim, textDisabled;
  COLORREF hover, pressed, checked, checkedBorder;
  COLORREF separator;
  COLORREF docTabs, docTabActive, docTabHover;
  COLORREF status, statusText;
  COLORREF canvas;       // area around document pages (Writer)
  COLORREF input, inputText;  // edit / combo boxes inside the chrome
};

ThemeMode GetThemeMode();
void SetThemeMode(ThemeMode m);  // persists ("Theme" setting) and broadcasts ThemeChangedMsg()
bool IsDarkTheme();              // effective state (System follows Windows "app mode")
void RefreshSystemTheme();       // re-read the Windows setting; broadcasts when the result changed
const Palette& Pal();
UINT ThemeChangedMsg();
// Module accent colour. kind: 0 app, 1 writer, 2 sheet, 3 slides, 4 pdf (lighter in dark mode).
COLORREF AccentColor(int kind);

void InitTheme();                          // once at startup (dark popup menus where supported)
void ApplyDarkTitleBar(HWND top);          // DWMWA_USE_IMMERSIVE_DARK_MODE
void ThemeScrollbars(HWND h);              // DarkMode_Explorer scroll bars on one window
void AllowDarkMode(HWND h);                // lets popup menus owned by h follow the dark theme
void ApplyThemeToTree(HWND top);           // title bar + scroll bars of every descendant with scroll bars
void BroadcastThemeChanged();

// Small GDI helpers.
void FillSolid(HDC dc, const RECT& rc, COLORREF c);
void FillRound(HDC dc, const RECT& rc, int radius, COLORREF fill, COLORREF border);
HBRUSH CachedBrush(COLORREF c);  // owned by the theme module, do not delete
COLORREF Blend(COLORREF a, COLORREF b, int pctB);

}  // namespace qcsd
