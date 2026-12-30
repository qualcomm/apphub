// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <string>
#include <vector>
#include <cstdint>

#define QCOM_SMARTDESK_VERSION_W L"1.0.0"
#define QCOM_SMARTDESK_NAME_W L"QCOM-SmartDesk"

namespace qcsd {

using bytes = std::vector<uint8_t>;

// ---- language ----
bool IsChinese();
void SetLanguage(int zh);  // 1 = Chinese, 0 = English
inline const wchar_t* tr(const wchar_t* en, const wchar_t* zh) { return IsChinese() ? zh : en; }

// ---- strings ----
std::wstring U16(const std::string& s);
std::string U8(const std::wstring& s);
std::wstring Lower(std::wstring s);
std::string LowerA(std::string s);
std::wstring Trim(const std::wstring& s);
std::wstring Fmt(const wchar_t* f, ...);
std::string FmtA(const char* f, ...);
std::wstring FileExt(const std::wstring& path);   // lower case, no dot
std::wstring FileName(const std::wstring& path);
std::wstring ReplaceExt(const std::wstring& path, const std::wstring& ext);
std::wstring ExeDir();

// ---- files ----
bool ReadFileBytes(const std::wstring& path, bytes& out);
bool WriteFileBytes(const std::wstring& path, const void* data, size_t n);
inline bool WriteFileBytes(const std::wstring& path, const std::string& s) { return WriteFileBytes(path, s.data(), s.size()); }
inline bool WriteFileBytes(const std::wstring& path, const bytes& b) { return WriteFileBytes(path, b.data(), b.size()); }
std::wstring DecodeText(const bytes& b);           // UTF-8 / UTF-16 BOM / ANSI(GBK) detection

// ---- dialogs ----
std::wstring OpenFileDlg(HWND owner, const wchar_t* filter, const wchar_t* title = nullptr);
std::wstring SaveFileDlg(HWND owner, const wchar_t* filter, const wchar_t* defExt, const std::wstring& initial, int* filterIndex = nullptr);
bool PickColor(HWND owner, COLORREF& c);
void ErrorBox(HWND owner, const std::wstring& msg);
void InfoBox(HWND owner, const std::wstring& msg);
void ReportError(HWND owner, bool headless, const std::wstring& msg);  // stderr when headless

// ---- misc ui ----
int Dpi(HWND h);
inline int Sc(HWND h, int v) { return MulDiv(v, Dpi(h), 96); }
HFONT UiFont(int dpi, int pt = 9, bool bold = false);
std::wstring InputBox(HWND owner, const std::wstring& title, const std::wstring& prompt, const std::wstring& def, bool* ok = nullptr);
void AddRecent(const std::wstring& path);
std::vector<std::wstring> GetRecent();
void SaveRecent(const std::vector<std::wstring>& list);
void RemoveRecent(const std::wstring& path);
// ---- settings: DWORD values under HKCU\Software\QCOM-SmartDesk ("Language", "Theme", "Tabs", "RibbonCollapsed") ----
DWORD GetSettingInt(const wchar_t* name, DWORD def);
void SetSettingInt(const wchar_t* name, DWORD value);
std::wstring GetSettingStr(const wchar_t* name, const std::wstring& def = L"");
void SetSettingStr(const wchar_t* name, const std::wstring& value);
std::wstring ColorHex(COLORREF c);            // "RRGGBB"
bool ParseHex(const std::string& s, COLORREF& c);

// Window-counting so the process exits when the last document window closes.
void WindowOpened();
void WindowClosed();

}  // namespace qcsd
