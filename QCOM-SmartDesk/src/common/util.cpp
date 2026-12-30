// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
#include "util.h"
#include <commdlg.h>
#include <shellapi.h>
#include <cstdarg>
#include <cstdio>
#include <algorithm>

namespace qcsd {

static int g_lang = -1;
bool IsChinese() {
  if (g_lang < 0) {
    LANGID id = GetUserDefaultUILanguage();
    g_lang = (PRIMARYLANGID(id) == LANG_CHINESE) ? 1 : 0;
  }
  return g_lang == 1;
}
void SetLanguage(int zh) { g_lang = zh ? 1 : 0; }

std::wstring U16(const std::string& s) {
  if (s.empty()) return {};
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
  std::wstring w(n, 0);
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
  return w;
}
std::string U8(const std::wstring& w) {
  if (w.empty()) return {};
  int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
  std::string s(n, 0);
  WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
  return s;
}
std::wstring Lower(std::wstring s) {
  for (auto& c : s) c = (wchar_t)towlower(c);
  return s;
}
std::string LowerA(std::string s) {
  for (auto& c : s) c = (char)tolower((unsigned char)c);
  return s;
}
std::wstring Trim(const std::wstring& s) {
  size_t a = s.find_first_not_of(L" \t\r\n");
  if (a == std::wstring::npos) return L"";
  size_t b = s.find_last_not_of(L" \t\r\n");
  return s.substr(a, b - a + 1);
}
std::wstring Fmt(const wchar_t* f, ...) {
  wchar_t buf[2048];
  va_list ap;
  va_start(ap, f);
  _vsnwprintf_s(buf, _TRUNCATE, f, ap);
  va_end(ap);
  return buf;
}
std::string FmtA(const char* f, ...) {
  char buf[2048];
  va_list ap;
  va_start(ap, f);
  _vsnprintf_s(buf, _TRUNCATE, f, ap);
  va_end(ap);
  return buf;
}
std::wstring FileExt(const std::wstring& p) {
  size_t d = p.find_last_of(L'.');
  size_t s = p.find_last_of(L"\\/");
  if (d == std::wstring::npos || (s != std::wstring::npos && d < s)) return L"";
  return Lower(p.substr(d + 1));
}
std::wstring FileName(const std::wstring& p) {
  size_t s = p.find_last_of(L"\\/");
  return s == std::wstring::npos ? p : p.substr(s + 1);
}
std::wstring ReplaceExt(const std::wstring& p, const std::wstring& ext) {
  size_t d = p.find_last_of(L'.');
  size_t s = p.find_last_of(L"\\/");
  if (d == std::wstring::npos || (s != std::wstring::npos && d < s)) return p + L"." + ext;
  return p.substr(0, d + 1) + ext;
}
std::wstring ExeDir() {
  wchar_t b[MAX_PATH];
  GetModuleFileNameW(nullptr, b, MAX_PATH);
  std::wstring s = b;
  return s.substr(0, s.find_last_of(L'\\'));
}

bool ReadFileBytes(const std::wstring& path, bytes& out) {
  HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER sz;
  GetFileSizeEx(h, &sz);
  if (sz.QuadPart > 0x7fffffff) { CloseHandle(h); return false; }
  out.resize((size_t)sz.QuadPart);
  DWORD rd = 0;
  BOOL ok = out.empty() ? TRUE : ReadFile(h, out.data(), (DWORD)out.size(), &rd, nullptr);
  CloseHandle(h);
  return ok && rd == out.size();
}
bool WriteFileBytes(const std::wstring& path, const void* data, size_t n) {
  std::wstring tmp = path + L".qcsdtmp";
  HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  DWORD wr = 0;
  BOOL ok = n == 0 ? TRUE : WriteFile(h, data, (DWORD)n, &wr, nullptr);
  CloseHandle(h);
  if (!ok || wr != n) { DeleteFileW(tmp.c_str()); return false; }
  if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) { DeleteFileW(tmp.c_str()); return false; }
  return true;
}
std::wstring DecodeText(const bytes& b) {
  if (b.size() >= 2 && b[0] == 0xFF && b[1] == 0xFE)
    return std::wstring((const wchar_t*)(b.data() + 2), (b.size() - 2) / 2);
  if (b.size() >= 2 && b[0] == 0xFE && b[1] == 0xFF) {
    std::wstring w;
    for (size_t i = 2; i + 1 < b.size(); i += 2) w += (wchar_t)((b[i] << 8) | b[i + 1]);
    return w;
  }
  size_t off = (b.size() >= 3 && b[0] == 0xEF && b[1] == 0xBB && b[2] == 0xBF) ? 3 : 0;
  std::string s((const char*)b.data() + off, b.size() - off);
  if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), nullptr, 0) > 0 || s.empty())
    return U16(s);
  int n = MultiByteToWideChar(CP_ACP, 0, s.data(), (int)s.size(), nullptr, 0);
  std::wstring w(n, 0);
  MultiByteToWideChar(CP_ACP, 0, s.data(), (int)s.size(), &w[0], n);
  return w;
}

static std::wstring FilterZ(const wchar_t* f) {
  std::wstring s = f;
  for (auto& c : s) if (c == L'|') c = 0;
  s.push_back(0);
  return s;
}
std::wstring OpenFileDlg(HWND owner, const wchar_t* filter, const wchar_t* title) {
  wchar_t buf[MAX_PATH * 4] = {0};
  std::wstring flt = FilterZ(filter);
  OPENFILENAMEW of = {sizeof(of)};
  of.hwndOwner = owner;
  of.lpstrFilter = flt.c_str();
  of.lpstrFile = buf;
  of.nMaxFile = MAX_PATH * 4;
  of.lpstrTitle = title;
  of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER;
  return GetOpenFileNameW(&of) ? buf : L"";
}
std::wstring SaveFileDlg(HWND owner, const wchar_t* filter, const wchar_t* defExt, const std::wstring& initial, int* idx) {
  wchar_t buf[MAX_PATH * 4] = {0};
  wcsncpy_s(buf, initial.c_str(), _TRUNCATE);
  std::wstring flt = FilterZ(filter);
  OPENFILENAMEW of = {sizeof(of)};
  of.hwndOwner = owner;
  of.lpstrFilter = flt.c_str();
  of.lpstrFile = buf;
  of.nMaxFile = MAX_PATH * 4;
  of.lpstrDefExt = defExt;
  of.nFilterIndex = idx ? *idx : 1;
  of.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_EXPLORER;
  if (!GetSaveFileNameW(&of)) return L"";
  if (idx) *idx = of.nFilterIndex;
  return buf;
}
bool PickColor(HWND owner, COLORREF& c) {
  static COLORREF custom[16] = {0};
  CHOOSECOLORW cc = {sizeof(cc)};
  cc.hwndOwner = owner;
  cc.rgbResult = c;
  cc.lpCustColors = custom;
  cc.Flags = CC_FULLOPEN | CC_RGBINIT;
  if (!ChooseColorW(&cc)) return false;
  c = cc.rgbResult;
  return true;
}
void ErrorBox(HWND o, const std::wstring& m) { MessageBoxW(o, m.c_str(), QCOM_SMARTDESK_NAME_W, MB_ICONERROR); }
void InfoBox(HWND o, const std::wstring& m) { MessageBoxW(o, m.c_str(), QCOM_SMARTDESK_NAME_W, MB_ICONINFORMATION); }
void ReportError(HWND o, bool headless, const std::wstring& m) {
  if (!headless) { ErrorBox(o, m); return; }
  fprintf(stderr, "%s\n", U8(m).c_str());
  fflush(stderr);
}

int Dpi(HWND h) {
  typedef UINT(WINAPI * F)(HWND);
  static F f = (F)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow");
  if (f && h) return (int)f(h);
  HDC dc = GetDC(nullptr);
  int d = GetDeviceCaps(dc, LOGPIXELSY);
  ReleaseDC(nullptr, dc);
  return d;
}
HFONT UiFont(int dpi, int pt, bool bold) {
  return CreateFontW(-MulDiv(pt, dpi, 72), 0, 0, 0, bold ? FW_SEMIBOLD : FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                     CLEARTYPE_QUALITY, 0, IsChinese() ? L"Microsoft YaHei UI" : L"Segoe UI");
}

// ---- InputBox: small modal window ----
struct IbState { HWND edit; std::wstring value; bool ok, done; };
static LRESULT CALLBACK IbProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  IbState* st = (IbState*)GetWindowLongPtrW(h, GWLP_USERDATA);
  switch (m) {
    case WM_COMMAND:
      if (LOWORD(w) == IDOK || LOWORD(w) == IDCANCEL) {
        if (LOWORD(w) == IDOK) {
          int n = GetWindowTextLengthW(st->edit);
          std::wstring s(n + 1, 0);
          GetWindowTextW(st->edit, &s[0], n + 1);
          s.resize(n);
          st->value = s;
          st->ok = true;
        }
        st->done = true;
      }
      return 0;
    case WM_CLOSE: st->done = true; return 0;
  }
  return DefWindowProcW(h, m, w, l);
}
std::wstring InputBox(HWND owner, const std::wstring& title, const std::wstring& prompt, const std::wstring& def, bool* okOut) {
  static bool reg = false;
  if (!reg) {
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = IbProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"QCSDInputBox";
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    reg = true;
  }
  IbState st = {nullptr, def, false, false};
  int d = Dpi(owner);
  auto S = [&](int v) { return MulDiv(v, d, 96); };
  RECT orc;
  GetWindowRect(owner ? owner : GetDesktopWindow(), &orc);
  HFONT f = UiFont(d);
  int extra = 0;  // a long prompt wraps: grow the box instead of clipping the second line
  {
    HDC sdc = GetDC(nullptr);
    HGDIOBJ of0 = SelectObject(sdc, f);
    RECT pr = {0, 0, S(350), 0};
    DrawTextW(sdc, prompt.c_str(), -1, &pr, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(sdc, of0);
    ReleaseDC(nullptr, sdc);
    extra = std::max<int>(0, pr.bottom - S(20));
  }
  int W = S(380), H = S(160) + extra;
  HWND h = CreateWindowExW(WS_EX_DLGMODALFRAME, L"QCSDInputBox", title.c_str(), WS_POPUP | WS_CAPTION | WS_SYSMENU,
                           (orc.left + orc.right - W) / 2, (orc.top + orc.bottom - H) / 2, W, H, owner, nullptr,
                           GetModuleHandleW(nullptr), nullptr);
  SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)&st);
  HWND lbl = CreateWindowW(L"STATIC", prompt.c_str(), WS_CHILD | WS_VISIBLE | SS_NOPREFIX, S(12), S(10), S(350), S(20) + extra, h, nullptr, nullptr, nullptr);
  st.edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", def.c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, S(12), S(34) + extra, S(350), S(24), h, nullptr, nullptr, nullptr);
  HWND ok = CreateWindowW(L"BUTTON", tr(L"OK", L"确定"), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, S(200), S(72) + extra, S(76), S(26), h, (HMENU)IDOK, nullptr, nullptr);
  HWND ca = CreateWindowW(L"BUTTON", tr(L"Cancel", L"取消"), WS_CHILD | WS_VISIBLE | WS_TABSTOP, S(286), S(72) + extra, S(76), S(26), h, (HMENU)IDCANCEL, nullptr, nullptr);
  for (HWND c : {lbl, st.edit, ok, ca}) SendMessageW(c, WM_SETFONT, (WPARAM)f, TRUE);
  SendMessageW(st.edit, EM_SETSEL, 0, -1);
  if (owner) EnableWindow(owner, FALSE);
  ShowWindow(h, SW_SHOW);
  SetFocus(st.edit);
  MSG msg;
  while (!st.done && GetMessageW(&msg, nullptr, 0, 0)) {
    if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN && (msg.hwnd == st.edit || GetParent(msg.hwnd) == h)) { SendMessageW(h, WM_COMMAND, IDOK, 0); continue; }
    if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) { st.done = true; continue; }
    if (!IsDialogMessageW(h, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
  }
  if (owner) { EnableWindow(owner, TRUE); SetActiveWindow(owner); }
  DestroyWindow(h);
  DeleteObject(f);
  if (okOut) *okOut = st.ok;
  return st.ok ? st.value : def;
}

static const wchar_t* kRegKey = L"Software\\QCOM-SmartDesk\\Recent";
std::vector<std::wstring> GetRecent() {
  std::vector<std::wstring> r;
  HKEY k;
  if (RegOpenKeyExW(HKEY_CURRENT_USER, kRegKey, 0, KEY_READ, &k) != ERROR_SUCCESS) return r;
  for (int i = 0; i < 12; i++) {
    wchar_t buf[MAX_PATH * 2];
    DWORD sz = sizeof(buf), type = 0;
    if (RegQueryValueExW(k, Fmt(L"%d", i).c_str(), nullptr, &type, (BYTE*)buf, &sz) == ERROR_SUCCESS && type == REG_SZ)
      r.push_back(buf);
  }
  RegCloseKey(k);
  return r;
}
void AddRecent(const std::wstring& path) {
  wchar_t full[MAX_PATH * 2];
  GetFullPathNameW(path.c_str(), MAX_PATH * 2, full, nullptr);
  auto r = GetRecent();
  r.erase(std::remove_if(r.begin(), r.end(), [&](const std::wstring& s) { return Lower(s) == Lower(full); }), r.end());
  r.insert(r.begin(), full);
  if (r.size() > 12) r.resize(12);
  SaveRecent(r);
}
void SaveRecent(const std::vector<std::wstring>& list) {
  HKEY k;
  if (RegCreateKeyExW(HKEY_CURRENT_USER, kRegKey, 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS) return;
  for (size_t i = 0; i < 12; i++) {
    if (i < list.size()) RegSetValueExW(k, Fmt(L"%d", (int)i).c_str(), 0, REG_SZ, (const BYTE*)list[i].c_str(), (DWORD)((list[i].size() + 1) * 2));
    else RegDeleteValueW(k, Fmt(L"%d", (int)i).c_str());
  }
  RegCloseKey(k);
}
void RemoveRecent(const std::wstring& path) {
  auto r = GetRecent();
  r.erase(std::remove_if(r.begin(), r.end(), [&](const std::wstring& s) { return Lower(s) == Lower(path); }), r.end());
  SaveRecent(r);
}

static const wchar_t* kSettingsKey = L"Software\\QCOM-SmartDesk";
std::wstring GetSettingStr(const wchar_t* name, const std::wstring& def) {
  HKEY k;
  if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\QCOM-SmartDesk", 0, KEY_READ, &k) != ERROR_SUCCESS) return def;
  wchar_t buf[1024];
  DWORD sz = sizeof(buf) - sizeof(wchar_t), type = 0;
  std::wstring r = def;
  if (RegQueryValueExW(k, name, nullptr, &type, (BYTE*)buf, &sz) == ERROR_SUCCESS && type == REG_SZ) {
    buf[sz / sizeof(wchar_t)] = 0;
    r = buf;
  }
  RegCloseKey(k);
  return r;
}

void SetSettingStr(const wchar_t* name, const std::wstring& value) {
  HKEY k;
  if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\QCOM-SmartDesk", 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS) return;
  RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)value.c_str(), (DWORD)((value.size() + 1) * sizeof(wchar_t)));
  RegCloseKey(k);
}

DWORD GetSettingInt(const wchar_t* name, DWORD def) {
  DWORD v = def, sz = sizeof(v), type = 0;
  HKEY k;
  if (RegOpenKeyExW(HKEY_CURRENT_USER, kSettingsKey, 0, KEY_READ, &k) != ERROR_SUCCESS) return def;
  if (RegQueryValueExW(k, name, nullptr, &type, (BYTE*)&v, &sz) != ERROR_SUCCESS || type != REG_DWORD) v = def;
  RegCloseKey(k);
  return v;
}
void SetSettingInt(const wchar_t* name, DWORD value) {
  HKEY k;
  if (RegCreateKeyExW(HKEY_CURRENT_USER, kSettingsKey, 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS) return;
  RegSetValueExW(k, name, 0, REG_DWORD, (const BYTE*)&value, sizeof(value));
  RegCloseKey(k);
}
std::wstring ColorHex(COLORREF c) { return Fmt(L"%02X%02X%02X", GetRValue(c), GetGValue(c), GetBValue(c)); }
bool ParseHex(const std::string& s, COLORREF& c) {
  if (s.size() < 6) return false;
  unsigned v = 0;
  for (int i = 0; i < 6; i++) {
    char ch = s[i];
    int d = (ch >= '0' && ch <= '9') ? ch - '0' : (ch >= 'a' && ch <= 'f') ? ch - 'a' + 10 : (ch >= 'A' && ch <= 'F') ? ch - 'A' + 10 : -1;
    if (d < 0) return false;
    v = v * 16 + d;
  }
  c = RGB((v >> 16) & 255, (v >> 8) & 255, v & 255);
  return true;
}

static int g_windows = 0;
void WindowOpened() { g_windows++; }
void WindowClosed() {
  if (--g_windows <= 0) PostQuitMessage(0);
}

}  // namespace qcsd
