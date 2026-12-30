// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
#include "theme.h"
#include <dwmapi.h>
#include <uxtheme.h>
#include <map>

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "uxtheme.lib")

namespace qcsd {

namespace {

int g_mode = -1;      // ThemeMode, -1 = not loaded
int g_sysDark = -1;   // cached Windows app mode

bool ReadSystemDark() {
  DWORD v = 1, sz = sizeof(v);
  if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme",
                   RRF_RT_REG_DWORD, nullptr, &v, &sz) != ERROR_SUCCESS)
    return false;
  return v == 0;
}

const Palette kLight = {
    RGB(232, 234, 237),  // chrome
    RGB(243, 243, 243),  // ribbon
    RGB(251, 251, 251),  // panel
    RGB(222, 222, 222),  // panelBorder
    RGB(32, 32, 32), RGB(96, 96, 96), RGB(160, 160, 160),
    RGB(230, 230, 230), RGB(214, 214, 214), RGB(208, 226, 248), RGB(140, 180, 230),
    RGB(214, 214, 214),
    RGB(226, 228, 232), RGB(243, 243, 243), RGB(236, 237, 240),
    RGB(243, 243, 243), RGB(70, 70, 70),
    RGB(232, 232, 236),
    RGB(255, 255, 255), RGB(20, 20, 20),
};
const Palette kDark = {
    RGB(28, 28, 28),
    RGB(41, 41, 41),
    RGB(50, 50, 50),
    RGB(66, 66, 66),
    RGB(238, 238, 238), RGB(170, 170, 170), RGB(110, 110, 110),
    RGB(66, 66, 66), RGB(84, 84, 84), RGB(52, 74, 104), RGB(86, 128, 186),
    RGB(74, 74, 74),
    RGB(32, 32, 32), RGB(41, 41, 41), RGB(48, 48, 48),
    RGB(36, 36, 36), RGB(200, 200, 200),
    RGB(38, 38, 40),
    RGB(30, 30, 30), RGB(235, 235, 235),
};

// uxtheme private ordinals (Windows 10 1809+): used only when present.
enum PreferredAppMode { Default, AllowDark, ForceDark, ForceLight };
using SetPreferredAppModeFn = int(WINAPI*)(int);
using FlushMenuThemesFn = void(WINAPI*)();
using AllowDarkModeForWindowFn = bool(WINAPI*)(HWND, bool);
SetPreferredAppModeFn g_setAppMode = nullptr;
FlushMenuThemesFn g_flushMenus = nullptr;
AllowDarkModeForWindowFn g_allowWnd = nullptr;
bool g_darkApi = false;

DWORD BuildNumber() {
  using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
  static DWORD build = 0;
  if (!build) {
    OSVERSIONINFOW vi = {sizeof(vi)};
    auto f = (RtlGetVersionFn)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    if (f && f(&vi) == 0) build = vi.dwBuildNumber;
  }
  return build;
}

using RefreshPolicyFn = void(WINAPI*)();
RefreshPolicyFn g_refreshPolicy = nullptr;

void ApplyMenuMode() {
  if (!g_darkApi) return;
  g_setAppMode(IsDarkTheme() ? ForceDark : ForceLight);
  if (g_refreshPolicy) g_refreshPolicy();
  g_flushMenus();
}

BOOL CALLBACK ThemeChildProc(HWND h, LPARAM) {
  LONG st = GetWindowLongW(h, GWL_STYLE);
  wchar_t cls[32] = {};
  GetClassNameW(h, cls, 32);
  if (_wcsicmp(cls, L"ComboBox") == 0) return TRUE;  // themed by its owner (ribbon)
  if (st & (WS_VSCROLL | WS_HSCROLL)) ThemeScrollbars(h);
  return TRUE;
}

}  // namespace

ThemeMode GetThemeMode() {
  if (g_mode < 0) {
    DWORD v = GetSettingInt(L"Theme", 0);
    g_mode = v <= 2 ? (int)v : 0;
  }
  return (ThemeMode)g_mode;
}

bool IsDarkTheme() {
  ThemeMode m = GetThemeMode();
  if (m == ThemeMode::Dark) return true;
  if (m == ThemeMode::Light) return false;
  if (g_sysDark < 0) g_sysDark = ReadSystemDark() ? 1 : 0;
  return g_sysDark == 1;
}

void SetThemeMode(ThemeMode m) {
  bool was = IsDarkTheme();
  g_mode = (int)m;
  SetSettingInt(L"Theme", (DWORD)m);
  g_sysDark = ReadSystemDark() ? 1 : 0;
  (void)was;
  ApplyMenuMode();
  BroadcastThemeChanged();
}

void RefreshSystemTheme() {
  int now = ReadSystemDark() ? 1 : 0;
  if (now == g_sysDark) return;
  g_sysDark = now;
  if (GetThemeMode() != ThemeMode::System) return;
  ApplyMenuMode();
  BroadcastThemeChanged();
}

const Palette& Pal() { return IsDarkTheme() ? kDark : kLight; }

UINT ThemeChangedMsg() {
  static UINT m = RegisterWindowMessageW(L"QCOM-SmartDesk.ThemeChanged");
  return m;
}

COLORREF AccentColor(int kind) {
  bool d = IsDarkTheme();
  switch (kind) {
    case 1: return d ? RGB(110, 160, 232) : RGB(43, 87, 154);
    case 2: return d ? RGB(92, 184, 128) : RGB(33, 115, 70);
    case 3: return d ? RGB(236, 128, 92) : RGB(196, 75, 37);
    case 4: return d ? RGB(236, 100, 100) : RGB(180, 38, 38);
    default: return d ? RGB(120, 160, 230) : RGB(52, 92, 170);
  }
}

void InitTheme() {
  if (BuildNumber() >= 17763) {
    HMODULE ux = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (ux) {
      g_setAppMode = (SetPreferredAppModeFn)GetProcAddress(ux, MAKEINTRESOURCEA(135));
      g_flushMenus = (FlushMenuThemesFn)GetProcAddress(ux, MAKEINTRESOURCEA(136));
      g_allowWnd = (AllowDarkModeForWindowFn)GetProcAddress(ux, MAKEINTRESOURCEA(133));
      g_refreshPolicy = (RefreshPolicyFn)GetProcAddress(ux, MAKEINTRESOURCEA(104));
      g_darkApi = g_setAppMode && g_flushMenus && BuildNumber() >= 18362;
    }
  }
  ApplyMenuMode();
}

void ApplyDarkTitleBar(HWND top) {
  BOOL dark = IsDarkTheme() ? TRUE : FALSE;
  if (g_allowWnd && g_darkApi) g_allowWnd(top, dark != FALSE);
  // 20 = DWMWA_USE_IMMERSIVE_DARK_MODE (Windows 10 20H1+), 19 on older builds.
  if (FAILED(DwmSetWindowAttribute(top, 20, &dark, sizeof(dark)))) DwmSetWindowAttribute(top, 19, &dark, sizeof(dark));
}

void AllowDarkMode(HWND h) {
  if (g_allowWnd && g_darkApi) g_allowWnd(h, IsDarkTheme());
}

void ThemeScrollbars(HWND h) {
  if (g_allowWnd && g_darkApi) g_allowWnd(h, IsDarkTheme());
  SetWindowTheme(h, IsDarkTheme() ? L"DarkMode_Explorer" : L"Explorer", nullptr);
}

void ApplyThemeToTree(HWND top) {
  ApplyDarkTitleBar(top);
  EnumChildWindows(top, ThemeChildProc, 0);
}

void BroadcastThemeChanged() {
  EnumThreadWindows(GetCurrentThreadId(), [](HWND h, LPARAM) -> BOOL {
    SendMessageW(h, ThemeChangedMsg(), 0, 0);
    return TRUE;
  }, 0);
}

HBRUSH CachedBrush(COLORREF c) {
  static std::map<COLORREF, HBRUSH> cache;
  auto it = cache.find(c);
  if (it != cache.end()) return it->second;
  HBRUSH b = CreateSolidBrush(c);
  cache[c] = b;
  return b;
}

void FillSolid(HDC dc, const RECT& rc, COLORREF c) { FillRect(dc, &rc, CachedBrush(c)); }

void FillRound(HDC dc, const RECT& rc, int radius, COLORREF fill, COLORREF border) {
  HBRUSH b = CachedBrush(fill);
  HPEN pn = CreatePen(PS_SOLID, 1, border);
  HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, pn);
  RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom, radius, radius);
  SelectObject(dc, ob);
  SelectObject(dc, op);
  DeleteObject(pn);
}

COLORREF Blend(COLORREF a, COLORREF b, int pct) {
  return RGB((GetRValue(a) * (100 - pct) + GetRValue(b) * pct) / 100, (GetGValue(a) * (100 - pct) + GetGValue(b) * pct) / 100,
             (GetBValue(a) * (100 - pct) + GetBValue(b) * pct) / 100);
}

}  // namespace qcsd
