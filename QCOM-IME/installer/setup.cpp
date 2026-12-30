// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause

// QCOM-IME setup: one x86 executable that runs on x64 and ARM64 Windows.
//   setup.exe            install (shows messages)
//   setup.exe /S         silent install (all three schemes unless /pinyin, /wubi86, /wubi98 or /modes=N is given)
//   setup.exe /uninstall remove (add /S for silent)
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <objidl.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <algorithm>
#include <functional>
#include <string>
namespace Gdiplus { using std::min; using std::max; }
#include <gdiplus.h>

static bool g_silent = false;
static bool g_addedToList = false;  // QCOM-IME was put into the signed-in user's keyboard list
static bool g_upgrade = false;      // reinstalling: running programs may still hold the DLL
// "langid:{CLSID}{profile}" as input.dll expects it
static const wchar_t* kTip = L"0804:{5B0A7F10-8C3E-4E5B-9D21-0A6C4E7D1A01}{5B0A7F10-8C3E-4E5B-9D21-0A6C4E7D1A02}";
static const wchar_t* kUninstKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\QCOM-IME";
static const wchar_t* kCfgKey = L"Software\\QCOM-IME";
enum { kModePinyin = 1, kModeWubi86 = 2, kModeWubi98 = 4 };

static void Msg(const std::wstring& s, UINT icon = MB_ICONINFORMATION) {
    if (!g_silent) MessageBoxW(nullptr, s.c_str(), L"QCOM输入法", MB_OK | icon);
}

static USHORT NativeMachine() {
    typedef BOOL(WINAPI * Fn)(HANDLE, USHORT*, USHORT*);
    Fn f = (Fn)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "IsWow64Process2");
    if (f) {
        USHORT proc = 0, nat = 0;
        if (f(GetCurrentProcess(), &proc, &nat) && nat) return nat;
    }
    BOOL wow = FALSE;
    IsWow64Process(GetCurrentProcess(), &wow);
    return wow ? IMAGE_FILE_MACHINE_AMD64 : IMAGE_FILE_MACHINE_I386;
}

static std::wstring Env(const wchar_t* n) {
    wchar_t b[MAX_PATH * 2];
    DWORD r = GetEnvironmentVariableW(n, b, MAX_PATH * 2);
    return r ? std::wstring(b, r) : L"";
}

static bool IsAdmin() {
    BOOL ok = FALSE;
    PSID sid = nullptr;
    SID_IDENTIFIER_AUTHORITY nt = SECURITY_NT_AUTHORITY;
    if (AllocateAndInitializeSid(&nt, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0, &sid)) {
        CheckTokenMembership(nullptr, sid, &ok);
        FreeSid(sid);
    }
    return ok;
}

static DWORD Run(const std::wstring& cmd, bool wait = true) {
    std::wstring c = cmd;
    STARTUPINFOW si = {sizeof(si)};
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(nullptr, &c[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return (DWORD)-1;
    DWORD code = 0;
    if (wait) { WaitForSingleObject(pi.hProcess, 120000); GetExitCodeProcess(pi.hProcess, &code); }
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    return code;
}

// Delete a file; if it is in use, rename it away and delete on reboot.
static void RemoveFile(const std::wstring& p) {
    if (DeleteFileW(p.c_str())) return;
    if (GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    std::wstring tmp = p + L".old" + std::to_wstring(GetTickCount());
    if (MoveFileExW(p.c_str(), tmp.c_str(), MOVEFILE_REPLACE_EXISTING)) MoveFileExW(tmp.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    else MoveFileExW(p.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
}

static bool PlaceFile(const std::wstring& from, const std::wstring& to) {
    if (CopyFileW(from.c_str(), to.c_str(), FALSE)) return true;
    RemoveFile(to);  // the file may be loaded by running apps
    return CopyFileW(from.c_str(), to.c_str(), FALSE) != 0;
}

static std::wstring Native64Regsvr() { return Env(L"windir") + L"\\Sysnative\\regsvr32.exe"; }
static std::wstring X86Regsvr() { return Env(L"windir") + L"\\SysWOW64\\regsvr32.exe"; }

static bool ExtractPayload(const std::wstring& cab) {
    HRSRC r = FindResourceW(nullptr, L"PAYLOAD", RT_RCDATA);
    if (!r) return false;
    HGLOBAL g = LoadResource(nullptr, r);
    void* p = LockResource(g);
    DWORD n = SizeofResource(nullptr, r), w;
    HANDLE h = CreateFileW(cab.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    BOOL ok = WriteFile(h, p, n, &w, nullptr) && w == n;
    CloseHandle(h);
    return ok != 0;
}

static std::wstring ProgramDir() {
    std::wstring pf = Env(L"ProgramW6432");
    return pf.empty() ? Env(L"ProgramFiles") : pf;
}

static std::wstring InstallDir() { return ProgramDir() + L"\\QCOM-IME"; }

static std::wstring NativeSub(USHORT m) { return m == IMAGE_FILE_MACHINE_ARM64 ? L"arm64x" : L"x64"; }

static DWORD ModesIn(const std::wstring& dir) {
    DWORD m = 0;
    if (GetFileAttributesW((dir + L"\\dict.txt").c_str()) != INVALID_FILE_ATTRIBUTES) m |= kModePinyin;
    if (GetFileAttributesW((dir + L"\\wubi.txt").c_str()) != INVALID_FILE_ATTRIBUTES) m |= kModeWubi86;
    if (GetFileAttributesW((dir + L"\\wubi98.txt").c_str()) != INVALID_FILE_ATTRIBUTES) m |= kModeWubi98;
    return m;
}

static bool CheckArch(USHORT m, std::wstring& err) {
    if (m != IMAGE_FILE_MACHINE_ARM64 && m != IMAGE_FILE_MACHINE_AMD64) { err = L"仅支持 64 位 (x64 / Arm64) Windows 系统。"; return false; }
#if defined(QCOM_IME_TARGET_ARM64)
    if (m != IMAGE_FILE_MACHINE_ARM64) { err = L"此安装包仅适用于 Windows Arm64，请改用 x64 或通用安装包。"; return false; }
#elif defined(QCOM_IME_TARGET_X64)
    if (m != IMAGE_FILE_MACHINE_AMD64) { err = L"此安装包仅适用于 Windows x64，请改用 Arm64 或通用安装包。"; return false; }
#endif
    return true;
}

using ProgressFn = std::function<void(int pct, const wchar_t* step)>;

// False when setup was elevated with another administrator account: "current user" is then not the person at the desktop.
static bool SameUserAsDesktop() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetShellWindow(), &pid);
    if (!pid) return true;
    auto userOf = [](HANDLE process, BYTE* buf, DWORD size) {
        HANDLE token = nullptr;
        if (!process || !OpenProcessToken(process, TOKEN_QUERY, &token)) return false;
        DWORD got = 0;
        BOOL ok = GetTokenInformation(token, TokenUser, buf, size, &got);
        CloseHandle(token);
        return ok != 0;
    };
    BYTE mine[256], shell[256];
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    bool ok = userOf(GetCurrentProcess(), mine, sizeof(mine)) && userOf(p, shell, sizeof(shell)) &&
              EqualSid(((TOKEN_USER*)mine)->User.Sid, ((TOKEN_USER*)shell)->User.Sid);
    if (p) CloseHandle(p);
    return ok;
}

// Adds (flags 0) or removes (flags 1 = ILOT_UNINSTALL) keyboard list entries of the current user.
static bool SetUserInputTip(const wchar_t* tips, DWORD flags) {
    HMODULE lib = LoadLibraryExW(L"input.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!lib) return false;
    typedef BOOL(WINAPI * Fn)(LPCWSTR, DWORD);
    Fn f = (Fn)GetProcAddress(lib, "InstallLayoutOrTip");
    bool ok = f && f(tips, flags);
    FreeLibrary(lib);
    return ok;
}

static int PerformInstall(DWORD modeMask, std::wstring& errOut, ProgressFn prog = nullptr) {
    auto step = [&](int p, const wchar_t* s) { if (prog) prog(p, s); };
    USHORT m = NativeMachine();
    if (!CheckArch(m, errOut)) return 2;
    modeMask &= 7;
    if (!modeMask) modeMask = kModePinyin;
    std::wstring dst = InstallDir(), sub = NativeSub(m);
    g_upgrade = GetFileAttributesW((dst + L"\\" + sub + L"\\QCOM-IME.dll").c_str()) != INVALID_FILE_ATTRIBUTES;

    step(12, L"正在释放安装包组件…");
    wchar_t tmpDir[MAX_PATH];
    GetTempPathW(MAX_PATH, tmpDir);
    std::wstring work = std::wstring(tmpDir) + L"QcomImeSetup" + std::to_wstring(GetTickCount());
    CreateDirectoryW(work.c_str(), nullptr);
    std::wstring cab = work + L"\\payload.cab";
    if (!ExtractPayload(cab)) { errOut = L"无法读取安装包内置载荷。"; return 3; }
    std::wstring ex = work + L"\\files";
    CreateDirectoryW(ex.c_str(), nullptr);
    std::wstring expand = Env(L"windir") + L"\\Sysnative\\expand.exe";
    if (GetFileAttributesW(expand.c_str()) == INVALID_FILE_ATTRIBUTES) expand = Env(L"windir") + L"\\System32\\expand.exe";
    if (Run(L"\"" + expand + L"\" \"" + cab + L"\" -F:* \"" + ex + L"\"") != 0) { errOut = L"解压安装包组件失败。"; return 4; }
    auto removeWork = [&] { Run(L"cmd.exe /c rmdir /s /q \"" + work + L"\"", false); };

    step(80, L"正在部署所选词库…");
    CreateDirectoryW(dst.c_str(), nullptr);
    CreateDirectoryW((dst + L"\\x86").c_str(), nullptr);
    CreateDirectoryW((dst + L"\\" + sub).c_str(), nullptr);

    bool ok = true;
    auto syncDict = [&](DWORD bit, const wchar_t* file) {
        if (modeMask & bit) ok = PlaceFile(ex + L"\\" + file, dst + L"\\" + file) && ok;
        else RemoveFile(dst + L"\\" + file);
    };
    syncDict(kModeWubi86, L"wubi.txt");
    syncDict(kModeWubi98, L"wubi98.txt");
    syncDict(kModePinyin, L"dict.txt");
    ok = PlaceFile(ex + L"\\assoc.txt", dst + L"\\assoc.txt") && ok;
    {
        CreateDirectoryW((dst + L"\\licenses").c_str(), nullptr);
        const wchar_t* lic[] = {L"LICENSE-QCOM-IME.txt", L"LICENSE-rime-ice.txt", L"LICENSE-rime-wubi.txt", L"LICENSE-98wubi-tables.txt", L"THIRD_PARTY.txt"};
        for (auto n : lic) PlaceFile(ex + L"\\" + n, dst + L"\\licenses\\" + n);
    }
    step(88, L"正在安装 64 位与 32 位输入法核心…");
    ok = PlaceFile(ex + L"\\x86_QCOM-IME.dll", dst + L"\\x86\\QCOM-IME.dll") && ok;
    ok = PlaceFile(ex + L"\\" + sub + L"_QCOM-IME.dll", dst + L"\\" + sub + L"\\QCOM-IME.dll") && ok;
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    // the installed copy may be the one running: copying it onto itself would delete it
    if (lstrcmpiW(self, (dst + L"\\setup.exe").c_str()) != 0) ok = PlaceFile(self, dst + L"\\setup.exe") && ok;
    if (!ok) { Run(L"cmd.exe /c rmdir /s /q \"" + work + L"\"", false); errOut = L"复制文件失败，请确认具有管理员权限。"; return 5; }

    step(94, L"正在向系统注册 QCOM输入法 服务…");
    const bool desktopUser = SameUserAsDesktop();
    DWORD r64 = Run(L"\"" + Native64Regsvr() + L"\" /s \"" + dst + L"\\" + sub + L"\\QCOM-IME.dll\"");
    DWORD r32 = Run(L"\"" + X86Regsvr() + L"\" /s \"" + dst + L"\\x86\\QCOM-IME.dll\"");

    DWORD firstMode = (modeMask & kModePinyin) ? 0 : (modeMask & kModeWubi86) ? 1 : 2;
    HKEY ck;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, kCfgKey, 0, nullptr, 0, KEY_WRITE | KEY_WOW64_64KEY, nullptr, &ck, nullptr) == ERROR_SUCCESS) {
        RegSetValueExW(ck, L"InstalledModes", 0, REG_DWORD, (BYTE*)&modeMask, 4);
        RegSetValueExW(ck, L"DefaultMode", 0, REG_DWORD, (BYTE*)&firstMode, 4);
        RegCloseKey(ck);
    }
    DWORD curUserMode = 99, cb = sizeof(curUserMode);
    if (RegGetValueW(HKEY_CURRENT_USER, kCfgKey, L"Mode", RRF_RT_REG_DWORD, nullptr, &curUserMode, &cb) != ERROR_SUCCESS ||
        curUserMode > 2 || !(modeMask & (1u << curUserMode))) {
        RegSetKeyValueW(HKEY_CURRENT_USER, kCfgKey, L"Mode", REG_DWORD, &firstMode, sizeof(firstMode));
    }

    HKEY k;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, kUninstKey, 0, nullptr, 0, KEY_WRITE | KEY_WOW64_64KEY, nullptr, &k, nullptr) == ERROR_SUCCESS) {
        auto S = [&](const wchar_t* n, const std::wstring& v) { RegSetValueExW(k, n, 0, REG_SZ, (BYTE*)v.c_str(), (DWORD)((v.size() + 1) * 2)); };
        S(L"DisplayName", L"QCOM输入法");
        S(L"DisplayVersion", L"1.0.0");
        S(L"Publisher", L"QCOM-IME");
        S(L"InstallLocation", dst);
        S(L"DisplayIcon", dst + L"\\setup.exe");
        S(L"UninstallString", L"\"" + dst + L"\\setup.exe\" /uninstall");
        DWORD one = 1;
        RegSetValueExW(k, L"NoModify", 0, REG_DWORD, (BYTE*)&one, 4);
        RegSetValueExW(k, L"NoRepair", 0, REG_DWORD, (BYTE*)&one, 4);
        RegCloseKey(k);
    }
    Run(L"cmd.exe /c rmdir /s /q \"" + work + L"\"", false);

    if (r64 != 0 || r32 != 0) {
        errOut = L"文件已复制，但输入法组件注册失败 (native=" + std::to_wstring(r64) + L", x86=" + std::to_wstring(r32) + L")。";
        return 6;
    }
    if (desktopUser) g_addedToList = SetUserInputTip(kTip, 0);
    step(100, L"安装已完成");
    return 0;
}

static void DeleteTree(const std::wstring& dir) {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            std::wstring n = fd.cFileName;
            if (n == L"." || n == L"..") continue;
            std::wstring p = dir + L"\\" + n;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) DeleteTree(p);
            else RemoveFile(p);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    if (!RemoveDirectoryW(dir.c_str())) MoveFileExW(dir.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
}

static int PerformUninstall() {
    USHORT m = NativeMachine();
    std::wstring dst = InstallDir(), sub = NativeSub(m);
    if (SameUserAsDesktop()) {  // while the profiles are still registered
        SetUserInputTip(kTip, 1);
    }
    Run(L"\"" + Native64Regsvr() + L"\" /u /s \"" + dst + L"\\" + sub + L"\\QCOM-IME.dll\"");
    Run(L"\"" + X86Regsvr() + L"\" /u /s \"" + dst + L"\\x86\\QCOM-IME.dll\"");
    HKEY root;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall", 0, KEY_WRITE | KEY_WOW64_64KEY, &root) == ERROR_SUCCESS) {
        SHDeleteKeyW(root, L"QCOM-IME");
        RegCloseKey(root);
    }
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"Software", 0, KEY_WRITE | KEY_WOW64_64KEY, &root) == ERROR_SUCCESS) {
        SHDeleteKeyW(root, L"QCOM-IME");
        RegCloseKey(root);
    }
    DeleteTree(dst + L"\\licenses");
    DeleteTree(dst + L"\\x86");
    DeleteTree(dst + L"\\arm64x");
    DeleteTree(dst + L"\\x64");
    RemoveFile(dst + L"\\dict.txt");
    RemoveFile(dst + L"\\wubi.txt");
    RemoveFile(dst + L"\\wubi98.txt");
    RemoveFile(dst + L"\\assoc.txt");
    RemoveFile(dst + L"\\setup.exe");
    Run(L"cmd.exe /c ping 127.0.0.1 -n 3 >nul & rmdir /s /q \"" + dst + L"\"", false);
    return 0;
}

// ---------------------------------------------------------------- modern Fluent setup wizard UI
enum { WM_WIZ_PROGRESS = WM_APP + 1, WM_WIZ_DONE = WM_APP + 2 };
enum WizPage { kPageSelect, kPageProgress, kPageDone, kPageError, kPageUninstConfirm, kPageUninstDone };
enum HitZone { kHitNone = 0, kHitClose, kHitPinyin, kHitWubi, kHitWb86, kHitWb98, kHitWbBoth, kHitPrimary, kHitSecondary };

static UINT WindowDpi(HWND h) {
    typedef UINT(WINAPI * Fn)(HWND);
    static Fn f = (Fn)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow");
    if (f && h) { UINT d = f(h); if (d) return d; }
    HDC dc = GetDC(nullptr);
    UINT d = dc ? (UINT)GetDeviceCaps(dc, LOGPIXELSX) : 96;
    if (dc) ReleaseDC(nullptr, dc);
    return d ? d : 96;
}

static void EnableRoundWindow(HWND h) {
    HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    if (!dwm) return;
    typedef HRESULT(WINAPI * Fn)(HWND, DWORD, LPCVOID, DWORD);
    Fn f = (Fn)GetProcAddress(dwm, "DwmSetWindowAttribute");
    DWORD round = 2;  // DWMWCP_ROUND
    if (f) f(h, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &round, sizeof(round));
    FreeLibrary(dwm);
}

static void RoundPath(Gdiplus::GraphicsPath& p, Gdiplus::RectF r, float rad) {
    float d = rad * 2.0f;
    if (d <= 0.5f) { p.AddRectangle(r); return; }
    p.AddArc(r.X, r.Y, d, d, 180, 90);
    p.AddArc(r.GetRight() - d, r.Y, d, d, 270, 90);
    p.AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0, 90);
    p.AddArc(r.X, r.GetBottom() - d, d, d, 90, 90);
    p.CloseFigure();
}

static void FillR(Gdiplus::Graphics& g, RECT rc, int rad, Gdiplus::Color c) {
    Gdiplus::GraphicsPath p;
    RoundPath(p, Gdiplus::RectF((float)rc.left, (float)rc.top, (float)(rc.right - rc.left), (float)(rc.bottom - rc.top)), (float)rad);
    Gdiplus::SolidBrush b(c);
    g.FillPath(&b, &p);
}

static void StrokeR(Gdiplus::Graphics& g, RECT rc, int rad, Gdiplus::Color c, float w = 1.0f) {
    Gdiplus::GraphicsPath p;
    RoundPath(p, Gdiplus::RectF((float)rc.left + 0.5f, (float)rc.top + 0.5f, (float)(rc.right - rc.left) - 1.0f, (float)(rc.bottom - rc.top) - 1.0f), (float)rad);
    Gdiplus::Pen pen(c, w);
    g.DrawPath(&pen, &p);
}

static void DrawCheckMark(Gdiplus::Graphics& g, RECT box, Gdiplus::Color c, float sw) {
    float x = (float)box.left, y = (float)box.top, w = (float)(box.right - box.left), h = (float)(box.bottom - box.top);
    Gdiplus::Pen pen(c, sw);
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    Gdiplus::PointF pts[3] = {{x + w * 0.24f, y + h * 0.52f}, {x + w * 0.44f, y + h * 0.72f}, {x + w * 0.77f, y + h * 0.30f}};
    g.DrawLines(&pen, pts, 3);
}

struct Wizard {
    HWND hwnd = nullptr;
    UINT dpi = 96;
    WizPage page = kPageSelect;
    bool optPinyin = true;
    bool optWubi = true;
    int wubiVer = 0;  // 0: 86版, 1: 98版, 2: 86+98双版
    int hover = kHitNone;
    int pct = 0;
    std::wstring statusText = L"准备就绪";
    std::wstring errorText;
    int exitCode = 0;
    bool busy = false;
    RECT rcClose = {}, rcPinyin = {}, rcWubi = {}, rcWb[3] = {}, rcPrimary = {}, rcSecondary = {};
    HFONT fTitle = nullptr, fSub = nullptr, fCard = nullptr, fBody = nullptr, fSmall = nullptr, fBtn = nullptr;

    int S(int v) const { return MulDiv(v, (int)dpi, 96); }
    DWORD SelectedMask() const {
        DWORD m = optPinyin ? kModePinyin : 0;
        if (optWubi) m |= (wubiVer == 0 ? kModeWubi86 : wubiVer == 1 ? kModeWubi98 : (kModeWubi86 | kModeWubi98));
        return m;
    }
    void InitFonts() {
        for (HFONT* f : {&fTitle, &fSub, &fCard, &fBody, &fSmall, &fBtn}) if (*f) { DeleteObject(*f); *f = nullptr; }
        auto mk = [&](int px, int w) {
            return CreateFontW(-S(px), 0, 0, 0, w, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft YaHei UI");
        };
        fTitle = mk(20, FW_SEMIBOLD);
        fSub = mk(13, FW_NORMAL);
        fCard = mk(15, FW_SEMIBOLD);
        fBody = mk(13, FW_NORMAL);
        fSmall = mk(12, FW_NORMAL);
        fBtn = mk(14, FW_SEMIBOLD);
    }
    ~Wizard() {
        for (HFONT* f : {&fTitle, &fSub, &fCard, &fBody, &fSmall, &fBtn}) if (*f) DeleteObject(*f);
    }

    static void DrawTxt(HDC dc, HFONT f, COLORREF c, RECT r, const std::wstring& s, UINT flags = DT_LEFT | DT_VCENTER | DT_SINGLELINE) {
        SelectObject(dc, f);
        SetTextColor(dc, c);
        DrawTextW(dc, s.c_str(), (int)s.size(), &r, flags | DT_NOPREFIX);
    }

    void Layout(int W, int H) {
        SetRectEmpty(&rcPinyin); SetRectEmpty(&rcWubi); SetRectEmpty(&rcSecondary);
        for (auto& r : rcWb) SetRectEmpty(&r);
        rcClose = {W - S(42), S(10), W - S(10), S(38)};
        int padX = S(28), footY = H - S(64);
        rcPrimary = {W - padX - S(124), footY + S(12), W - padX, footY + S(48)};
        if (page == kPageSelect) {
            rcPinyin = {padX, S(126), W - padX, S(202)};
            rcWubi = {padX, S(214), W - padX, S(334)};
            int bx = rcWubi.left + S(48), by = rcWubi.top + S(74), bh = S(30), gap = S(8);
            int w0 = S(96), w1 = S(96), w2 = S(132);
            rcWb[0] = {bx, by, bx + w0, by + bh};
            rcWb[1] = {rcWb[0].right + gap, by, rcWb[0].right + gap + w1, by + bh};
            rcWb[2] = {rcWb[1].right + gap, by, rcWb[1].right + gap + w2, by + bh};
            rcSecondary = {W - padX - S(124) - S(96), footY + S(12), W - padX - S(134), footY + S(48)};
        } else if (page == kPageDone) {
            rcSecondary = {padX, footY + S(12), padX + S(168), footY + S(48)};
        } else if (page == kPageUninstConfirm) {
            rcSecondary = {W - padX - S(124) - S(96), footY + S(12), W - padX - S(134), footY + S(48)};
        }
    }

    int HitTest(POINT p) const {
        if (!busy && PtInRect(&rcClose, p)) return kHitClose;
        if (page == kPageProgress) return kHitNone;
        if (page == kPageSelect) {
            for (int i = 0; i < 3; i++) if (PtInRect(&rcWb[i], p)) return kHitWb86 + i;
            if (PtInRect(&rcPinyin, p)) return kHitPinyin;
            if (PtInRect(&rcWubi, p)) return kHitWubi;
        }
        if (!busy && PtInRect(&rcPrimary, p)) return kHitPrimary;
        if (!busy && !IsRectEmpty(&rcSecondary) && PtInRect(&rcSecondary, p)) return kHitSecondary;
        return kHitNone;
    }

    void Paint(HDC outDc, int W, int H) {
        Layout(W, H);
        HDC dc = CreateCompatibleDC(outDc);
        BITMAPINFO bi = {};
        bi.bmiHeader = {sizeof(bi.bmiHeader), W, -H, 1, 32, BI_RGB};
        void* bits = nullptr;
        HBITMAP bmp = CreateDIBSection(outDc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        HGDIOBJ oldBmp = SelectObject(dc, bmp);
        HGDIOBJ oldFont = GetCurrentObject(dc, OBJ_FONT);
        SetBkMode(dc, TRANSPARENT);

        using Gdiplus::Color;
        const Color cBg(255, 246, 248, 252);
        const Color cCard(255, 255, 255, 255);
        const Color cAccent(255, 22, 107, 217);
        const Color cAccentHover(255, 16, 92, 194);
        const Color cAccentSoft(255, 236, 244, 255);
        const Color cBorder(255, 222, 228, 238);
        const Color cDanger(255, 212, 48, 48);

        {
            Gdiplus::Bitmap surf(W, H, W * 4, PixelFormat32bppPARGB, (BYTE*)bits);
            Gdiplus::Graphics g(&surf);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);

            Gdiplus::SolidBrush bgBrush(cBg);
            g.FillRectangle(&bgBrush, 0, 0, W, H);

            // Top brand header band
            Gdiplus::LinearGradientBrush hdr(Gdiplus::Point(0, 0), Gdiplus::Point(W, S(92)),
                                             Color(255, 18, 88, 192), Color(255, 36, 126, 232));
            g.FillRectangle(&hdr, 0, 0, W, S(92));

            // Brand logo badge: text cursor above a keyboard
            RECT logo = {S(28), S(22), S(28) + S(46), S(22) + S(46)};
            FillR(g, logo, S(12), Color(42, 255, 255, 255));
            StrokeR(g, logo, S(12), Color(95, 255, 255, 255));
            auto part = [&](int x, int y, int w, int h, int rad, Color c) {
                RECT r = {logo.left + S(x), logo.top + S(y), logo.left + S(x + w), logo.top + S(y + h)};
                FillR(g, r, S(rad), c);
            };
            const Color amber(255, 255, 196, 61), white(255, 255, 255, 255), keyCol(255, 26, 104, 210);
            part(18, 7, 10, 3, 1, amber);
            part(21, 8, 4, 12, 1, amber);
            part(18, 18, 10, 3, 1, amber);
            part(6, 24, 34, 17, 4, white);
            for (int i = 0; i < 5; i++) part(9 + i * 6, 27, 4, 3, 1, keyCol);
            for (int i = 0; i < 4; i++) part(12 + i * 6, 32, 4, 3, 1, keyCol);
            part(14, 37, 18, 2, 1, keyCol);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
            Gdiplus::FontFamily fam(L"Microsoft YaHei UI");
            Gdiplus::StringFormat sf(Gdiplus::StringFormat::GenericTypographic());
            sf.SetAlignment(Gdiplus::StringAlignmentCenter);
            sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            Gdiplus::SolidBrush whiteB(Color(255, 255, 255, 255));

            // Close button in top-right
            if (!busy) {
                if (hover == kHitClose) FillR(g, rcClose, S(6), Color(48, 255, 255, 255));
                Gdiplus::Pen xPen(Color(230, 255, 255, 255), std::max(1.5f, S(15) * 0.1f));
                int cx = (rcClose.left + rcClose.right) / 2, cy = (rcClose.top + rcClose.bottom) / 2, d = S(5);
                g.DrawLine(&xPen, cx - d, cy - d, cx + d, cy + d);
                g.DrawLine(&xPen, cx + d, cy - d, cx - d, cy + d);
            }

            // Footer bar
            int footY = H - S(64);
            Gdiplus::SolidBrush footB(cCard);
            g.FillRectangle(&footB, 0, footY, W, S(64));
            Gdiplus::SolidBrush lineB(cBorder);
            g.FillRectangle(&lineB, 0, footY, W, 1);

            if (page == kPageSelect) {
                auto drawOptionCard = [&](RECT rc, bool checked, bool hov) {
                    FillR(g, rc, S(10), checked ? Color(255, 250, 252, 255) : cCard);
                    StrokeR(g, rc, S(10), checked ? cAccent : (hov ? Color(255, 175, 195, 225) : cBorder), checked ? 1.6f : 1.0f);
                    RECT cb = {rc.left + S(16), rc.top + S(18), rc.left + S(36), rc.top + S(38)};
                    if (checked) {
                        FillR(g, cb, S(5), cAccent);
                        DrawCheckMark(g, cb, Color(255, 255, 255, 255), std::max(1.8f, S(2) * 1.0f));
                    } else {
                        FillR(g, cb, S(5), cCard);
                        StrokeR(g, cb, S(5), Color(255, 180, 190, 206), 1.3f);
                    }
                };
                drawOptionCard(rcPinyin, optPinyin, hover == kHitPinyin);
                drawOptionCard(rcWubi, optWubi, hover == kHitWubi);

                // Wubi 86 / 98 segmented selector pills
                for (int i = 0; i < 3; i++) {
                    bool sel = optWubi && wubiVer == i;
                    bool hov = hover == (kHitWb86 + i);
                    FillR(g, rcWb[i], S(7), sel ? cAccentSoft : (hov ? Color(255, 240, 244, 250) : Color(255, 245, 247, 251)));
                    StrokeR(g, rcWb[i], S(7), sel ? cAccent : cBorder, sel ? 1.4f : 1.0f);
                    int rDot = S(7), dy = (rcWb[i].top + rcWb[i].bottom - rDot) / 2, dx = rcWb[i].left + S(10);
                    Gdiplus::Pen rp(sel ? cAccent : Color(255, 170, 178, 192), 1.3f);
                    g.DrawEllipse(&rp, dx, dy, rDot, rDot);
                    if (sel) {
                        Gdiplus::SolidBrush rb(cAccent);
                        g.FillEllipse(&rb, dx + S(2), dy + S(2), rDot - S(4), rDot - S(4));
                    }
                }
            } else if (page == kPageProgress) {
                RECT card = {S(28), S(146), W - S(28), S(286)};
                FillR(g, card, S(12), cCard);
                StrokeR(g, card, S(12), cBorder);
                RECT track = {card.left + S(24), card.top + S(78), card.right - S(24), card.top + S(90)};
                FillR(g, track, S(6), Color(255, 232, 237, 245));
                int fw = (track.right - track.left) * std::max(4, pct) / 100;
                RECT fill = {track.left, track.top, track.left + fw, track.bottom};
                FillR(g, fill, S(6), cAccent);
            } else if (page == kPageDone || page == kPageUninstDone || page == kPageError || page == kPageUninstConfirm) {
                RECT card = {S(28), S(118), W - S(28), H - S(84)};
                FillR(g, card, S(12), cCard);
                StrokeR(g, card, S(12), cBorder);
                RECT badge = {card.left + S(22), card.top + S(20), card.left + S(56), card.top + S(54)};
                if (page == kPageDone || page == kPageUninstDone) {
                    Gdiplus::SolidBrush okB(Color(255, 24, 160, 88));
                    g.FillEllipse(&okB, badge.left, badge.top, badge.right - badge.left, badge.bottom - badge.top);
                    DrawCheckMark(g, badge, Color(255, 255, 255, 255), std::max(2.2f, S(2) * 1.2f));
                } else {
                    Gdiplus::SolidBrush warnB(page == kPageError ? cDanger : Color(255, 230, 140, 24));
                    g.FillEllipse(&warnB, badge.left, badge.top, badge.right - badge.left, badge.bottom - badge.top);
                    Gdiplus::Font fEx(&fam, (Gdiplus::REAL)S(20), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
                    g.DrawString(L"!", -1, &fEx, Gdiplus::RectF((float)badge.left, (float)badge.top, (float)(badge.right - badge.left), (float)(badge.bottom - badge.top)), &sf, &whiteB);
                }
            }

            // Footer buttons
            if (!busy && page != kPageProgress) {
                bool canGo = (page != kPageSelect) || (SelectedMask() != 0);
                bool isDanger = (page == kPageUninstConfirm);
                Color pCol = !canGo ? Color(255, 190, 200, 216)
                           : isDanger ? (hover == kHitPrimary ? Color(255, 188, 36, 36) : cDanger)
                           : (hover == kHitPrimary ? cAccentHover : cAccent);
                FillR(g, rcPrimary, S(8), pCol);
                if (!IsRectEmpty(&rcSecondary)) {
                    FillR(g, rcSecondary, S(8), hover == kHitSecondary ? Color(255, 236, 240, 248) : cCard);
                    StrokeR(g, rcSecondary, S(8), cBorder);
                }
            }
            // Outer window subtle border
            StrokeR(g, {0, 0, W, H}, S(8), Color(70, 0, 0, 0));
        }
        GdiFlush();

        // Crisp ClearType text pass
        USHORT mach = NativeMachine();
        std::wstring archTag = mach == IMAGE_FILE_MACHINE_ARM64 ? L"Windows Arm64 原生版" : L"Windows x64 版";
        DrawTxt(dc, fTitle, RGB(255, 255, 255), {S(86), S(20), W - S(50), S(50)},
                (page == kPageUninstConfirm || page == kPageUninstDone) ? L"QCOM输入法 卸载向导" : L"QCOM输入法 安装向导");
        DrawTxt(dc, fSub, RGB(218, 234, 255), {S(86), S(50), W - S(50), S(74)},
                L"轻量纯净 · 本地词库 · 输入时不联网  |  " + archTag);

        int padX = S(28), footY = H - S(64);
        if (page == kPageSelect) {
            DrawTxt(dc, fSmall, RGB(96, 106, 122), {padX, S(98), W - padX, S(122)},
                    L"请选择要安装的输入方案（可多选，安装后用 Ctrl+~ 快捷键切换）：");

            DrawTxt(dc, fCard, RGB(22, 30, 42), {rcPinyin.left + S(48), rcPinyin.top + S(14), rcPinyin.right - S(16), rcPinyin.top + S(40)}, L"拼音输入法");
            DrawTxt(dc, fBody, RGB(104, 114, 130), {rcPinyin.left + S(48), rcPinyin.top + S(42), rcPinyin.right - S(16), rcPinyin.top + S(66)},
                    L"全拼 · 智能联想 · 词库随安装包提供");

            DrawTxt(dc, fCard, RGB(22, 30, 42), {rcWubi.left + S(48), rcWubi.top + S(14), rcWubi.right - S(16), rcWubi.top + S(40)}, L"五笔输入法");
            DrawTxt(dc, fBody, RGB(104, 114, 130), {rcWubi.left + S(48), rcWubi.top + S(42), rcWubi.right - S(16), rcWubi.top + S(66)},
                    L"四码唯一自动上屏 · 第五码顶字 · 选择字根版本：");

            const wchar_t* wbLabels[3] = {L"86 版", L"98 版", L"86 + 98 双版"};
            for (int i = 0; i < 3; i++) {
                bool sel = optWubi && wubiVer == i;
                RECT tr = {rcWb[i].left + S(22), rcWb[i].top, rcWb[i].right - S(6), rcWb[i].bottom};
                DrawTxt(dc, fSmall, sel ? RGB(18, 96, 206) : (optWubi ? RGB(54, 62, 76) : RGB(140, 148, 162)), tr, wbLabels[i], DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }

            std::wstring footHint = SelectedMask() ? (L"安装位置：" + InstallDir()) : L"请至少勾选一种输入方案";
            DrawTxt(dc, fSmall, SelectedMask() ? RGB(120, 128, 142) : RGB(212, 48, 48), {padX, footY, rcSecondary.left - S(10), H}, footHint);
            DrawTxt(dc, fBody, RGB(64, 72, 86), rcSecondary, L"取消", DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            DrawTxt(dc, fBtn, RGB(255, 255, 255), rcPrimary, L"立即安装", DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else if (page == kPageProgress) {
            RECT card = {S(28), S(146), W - S(28), S(286)};
            DrawTxt(dc, fCard, RGB(24, 32, 46), {card.left + S(24), card.top + S(24), card.right - S(80), card.top + S(54)}, statusText);
            DrawTxt(dc, fSmall, RGB(22, 107, 217), {card.right - S(80), card.top + S(24), card.right - S(24), card.top + S(54)},
                    std::to_wstring(pct) + L"%", DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            DrawTxt(dc, fSmall, RGB(124, 132, 146), {card.left + S(24), card.top + S(102), card.right - S(24), card.top + S(128)},
                    L"正在配置系统文本服务组件，请稍候…");
        } else if (page == kPageDone) {
            RECT card = {S(28), S(118), W - S(28), H - S(84)};
            DrawTxt(dc, fCard, RGB(20, 30, 44), {card.left + S(68), card.top + S(18), card.right - S(20), card.top + S(44)}, L"QCOM输入法 已安装完成");
            DWORD m = SelectedMask();
            std::wstring list;
            if (m & kModePinyin) list += L"拼音输入";
            if (m & kModeWubi86) { if (!list.empty()) list += L"  /  "; list += L"五笔 86 版"; }
            if (m & kModeWubi98) { if (!list.empty()) list += L"  /  "; list += L"五笔 98 版"; }
            DrawTxt(dc, fSmall, RGB(22, 107, 217), {card.left + S(68), card.top + S(42), card.right - S(20), card.top + S(64)}, L"已启用方案：" + list);

            int count = ((m & 1) ? 1 : 0) + ((m & 2) ? 1 : 0) + ((m & 4) ? 1 : 0);
            std::wstring body = g_addedToList
                ? L"• 已添加到输入法列表，按 Win + 空格 切换到 “QCOM输入法”。\n"
                : L"• 请前往「设置 → 时间和语言 → 中文(简体) → 键盘」手动添加 “QCOM输入法”。\n";
            if (g_upgrade) body += L"• 重要：请注销并重新登录。安装前已打开的程序仍在使用之前加载的文件。\n";
            body += L"• 快捷键：单按 Shift 切换中/英文";
            body += count > 1 ? L"；按 Ctrl + ~ 在已安装的方案间切换。" : L"。";
            RECT br = {card.left + S(24), card.top + S(78), card.right - S(24), card.bottom - S(16)};
            SelectObject(dc, fBody); SetTextColor(dc, RGB(74, 84, 98));
            DrawTextW(dc, body.c_str(), (int)body.size(), &br, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);

            DrawTxt(dc, fBody, RGB(44, 52, 66), rcSecondary, L"打开语言与键盘设置", DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            DrawTxt(dc, fBtn, RGB(255, 255, 255), rcPrimary, L"完成", DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else if (page == kPageUninstConfirm) {
            RECT card = {S(28), S(118), W - S(28), H - S(84)};
            DrawTxt(dc, fCard, RGB(20, 30, 44), {card.left + S(68), card.top + S(24), card.right - S(20), card.top + S(52)}, L"确定要卸载 QCOM输入法 吗？");
            std::wstring body = L"卸载程序将从系统中注销 QCOM输入法，并移除词库与程序文件：\n" + InstallDir() + L"\n\n若部分文件正被已打开的程序占用，将在下次重启系统后自动清理。";
            RECT br = {card.left + S(24), card.top + S(74), card.right - S(24), card.bottom - S(16)};
            SelectObject(dc, fBody); SetTextColor(dc, RGB(74, 84, 98));
            DrawTextW(dc, body.c_str(), (int)body.size(), &br, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
            DrawTxt(dc, fBody, RGB(64, 72, 86), rcSecondary, L"取消", DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            DrawTxt(dc, fBtn, RGB(255, 255, 255), rcPrimary, L"确认卸载", DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else if (page == kPageUninstDone) {
            RECT card = {S(28), S(118), W - S(28), H - S(84)};
            DrawTxt(dc, fCard, RGB(20, 30, 44), {card.left + S(68), card.top + S(24), card.right - S(20), card.top + S(52)}, L"已卸载 QCOM输入法");
            DrawTxt(dc, fBody, RGB(74, 84, 98), {card.left + S(24), card.top + S(74), card.right - S(24), card.top + S(120)},
                    L"系统输入法组件已移除，被占用的残留文件将在重启电脑后彻底清除。");
            DrawTxt(dc, fBtn, RGB(255, 255, 255), rcPrimary, L"关闭", DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else if (page == kPageError) {
            RECT card = {S(28), S(118), W - S(28), H - S(84)};
            DrawTxt(dc, fCard, RGB(196, 36, 36), {card.left + S(68), card.top + S(24), card.right - S(20), card.top + S(52)}, L"操作未能完成");
            RECT br = {card.left + S(24), card.top + S(74), card.right - S(24), card.bottom - S(16)};
            SelectObject(dc, fBody); SetTextColor(dc, RGB(74, 84, 98));
            DrawTextW(dc, errorText.c_str(), (int)errorText.size(), &br, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
            DrawTxt(dc, fBtn, RGB(255, 255, 255), rcPrimary, L"关闭", DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }

        BitBlt(outDc, 0, 0, W, H, dc, 0, 0, SRCCOPY);
        SelectObject(dc, oldFont);
        SelectObject(dc, oldBmp);
        DeleteObject(bmp);
        DeleteDC(dc);
    }

    static DWORD WINAPI InstallWorker(LPVOID param) {
        Wizard* w = (Wizard*)param;
        std::wstring err;
        int rc = PerformInstall(w->SelectedMask(), err, [w](int p, const wchar_t* s) {
            wchar_t* copy = _wcsdup(s);
            PostMessageW(w->hwnd, WM_WIZ_PROGRESS, (WPARAM)p, (LPARAM)copy);
        });
        wchar_t* errCopy = _wcsdup(err.c_str());
        PostMessageW(w->hwnd, WM_WIZ_DONE, (WPARAM)rc, (LPARAM)errCopy);
        return 0;
    }

    void StartInstall() {
        if (!SelectedMask() || busy) return;
        busy = true;
        pct = 5;
        statusText = L"正在准备安装环境…";
        page = kPageProgress;
        InvalidateRect(hwnd, nullptr, FALSE);
        HANDLE th = CreateThread(nullptr, 0, InstallWorker, this, 0, nullptr);
        if (th) CloseHandle(th);
    }

    void OnClick(int hit) {
        if (hit == kHitClose) { DestroyWindow(hwnd); return; }
        if (page == kPageProgress) return;
        if (page == kPageSelect) {
            if (hit == kHitPinyin) optPinyin = !optPinyin;
            else if (hit == kHitWubi) optWubi = !optWubi;
            else if (hit >= kHitWb86 && hit <= kHitWbBoth) { optWubi = true; wubiVer = hit - kHitWb86; }
            else if (hit == kHitSecondary) { exitCode = 0; DestroyWindow(hwnd); return; }
            else if (hit == kHitPrimary) { StartInstall(); return; }
            InvalidateRect(hwnd, nullptr, FALSE);
        } else if (page == kPageDone) {
            if (hit == kHitSecondary) ShellExecuteW(hwnd, L"open", L"ms-settings:regionlanguage", nullptr, nullptr, SW_SHOWNORMAL);
            else if (hit == kHitPrimary) DestroyWindow(hwnd);
        } else if (page == kPageUninstConfirm) {
            if (hit == kHitSecondary) DestroyWindow(hwnd);
            else if (hit == kHitPrimary) {
                busy = true;
                exitCode = PerformUninstall();
                busy = false;
                page = kPageUninstDone;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        } else if (page == kPageUninstDone || page == kPageError) {
            if (hit == kHitPrimary) DestroyWindow(hwnd);
        }
    }

    static LRESULT CALLBACK Proc(HWND h, UINT msg, WPARAM w, LPARAM l) {
        if (msg == WM_NCCREATE) SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)l)->lpCreateParams);
        Wizard* self = (Wizard*)GetWindowLongPtrW(h, GWLP_USERDATA);
        if (!self) return DefWindowProcW(h, msg, w, l);
        switch (msg) {
        case WM_ERASEBKGND: return 1;
        case WM_DPICHANGED: {
            self->dpi = HIWORD(w);
            self->InitFonts();
            RECT* nr = (RECT*)l;
            SetWindowPos(h, nullptr, nr->left, nr->top, nr->right - nr->left, nr->bottom - nr->top, SWP_NOZORDER | SWP_NOACTIVATE);
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(h, &ps);
            RECT rc; GetClientRect(h, &rc);
            self->Paint(dc, rc.right, rc.bottom);
            EndPaint(h, &ps);
            return 0;
        }
        case WM_SETCURSOR: {
            if (LOWORD(l) == HTCLIENT) {
                POINT p; GetCursorPos(&p); ScreenToClient(h, &p);
                int hit = self->HitTest(p);
                bool activeHit = hit != kHitNone && !(self->page == kPageSelect && hit == kHitPrimary && !self->SelectedMask());
                SetCursor(LoadCursorW(nullptr, activeHit ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;
        }
        case WM_MOUSEMOVE: {
            TRACKMOUSEEVENT tme = {sizeof(tme), TME_LEAVE, h, 0};
            TrackMouseEvent(&tme);
            int hit = self->HitTest({GET_X_LPARAM(l), GET_Y_LPARAM(l)});
            if (hit != self->hover) { self->hover = hit; InvalidateRect(h, nullptr, FALSE); }
            return 0;
        }
        case WM_MOUSELEAVE:
            if (self->hover != kHitNone) { self->hover = kHitNone; InvalidateRect(h, nullptr, FALSE); }
            return 0;
        case WM_LBUTTONDOWN: {
            POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            int hit = self->HitTest(p);
            if (hit != kHitNone) self->OnClick(hit);
            else if (p.y < self->S(92)) SendMessageW(h, WM_NCLBUTTONDOWN, HTCAPTION, 0);  // drag by header band
            return 0;
        }
        case WM_KEYDOWN:
            if (w == VK_ESCAPE && !self->busy) DestroyWindow(h);
            else if (w == VK_RETURN && !self->busy) self->OnClick(kHitPrimary);
            return 0;
        case WM_WIZ_PROGRESS: {
            wchar_t* s = (wchar_t*)l;
            self->pct = (int)w;
            if (s) { self->statusText = s; free(s); }
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        case WM_WIZ_DONE: {
            wchar_t* err = (wchar_t*)l;
            self->busy = false;
            self->exitCode = (int)w;
            self->errorText = err ? err : L"";
            if (err) free(err);
            self->page = self->exitCode == 0 ? kPageDone : kPageError;
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        case WM_CLOSE:
            if (!self->busy) break;
            return 0;
        case WM_DESTROY:
            PostQuitMessage(self->exitCode);
            return 0;
        }
        return DefWindowProcW(h, msg, w, l);
    }
};

static int RunWizard(HINSTANCE hInst, bool uninstall) {
    ULONG_PTR gdiToken = 0;
    Gdiplus::GdiplusStartupInput gsi;
    Gdiplus::GdiplusStartup(&gdiToken, &gsi, nullptr);

    Wizard wiz;
    USHORT m = NativeMachine();
    std::wstring archErr;
    if (!uninstall && !CheckArch(m, archErr)) {
        wiz.page = kPageError;
        wiz.errorText = archErr;
        wiz.exitCode = 2;
    } else if (uninstall) {
        wiz.page = kPageUninstConfirm;
    } else {
        DWORD ex = ModesIn(InstallDir());  // reinstalling: keep the schemes already chosen
        if (ex) {
            DWORD wb = ex & (kModeWubi86 | kModeWubi98);
            wiz.optWubi = wb != 0;
            if (wb == (kModeWubi86 | kModeWubi98)) wiz.wubiVer = 2;
            else if (wb == kModeWubi98) wiz.wubiVer = 1;
            else wiz.wubiVer = 0;
        }
    }

    WNDCLASSEXW wc = {sizeof(wc)};
    wc.lpfnWndProc = Wizard::Proc;
    wc.hInstance = hInst;
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(1));
    wc.hIconSm = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"QcomImeSetupWizard";
    RegisterClassExW(&wc);

    wiz.dpi = WindowDpi(nullptr);
    wiz.InitFonts();
    int W = wiz.S(530), H = wiz.S(uninstall ? 372 : 424);
    int sx = (GetSystemMetrics(SM_CXSCREEN) - W) / 2, sy = (GetSystemMetrics(SM_CYSCREEN) - H) / 2;
    wiz.hwnd = CreateWindowExW(WS_EX_APPWINDOW, wc.lpszClassName, L"QCOM输入法 安装向导", WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU,
                               sx, sy, W, H, nullptr, nullptr, hInst, &wiz);
    EnableRoundWindow(wiz.hwnd);
    ShowWindow(wiz.hwnd, SW_SHOW);
    UpdateWindow(wiz.hwnd);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    Gdiplus::GdiplusShutdown(gdiToken);
    return (int)msg.wParam;
}

static DWORD ParseSilentModes(const std::wstring& cmd) {
    size_t p = cmd.find(L"/modes=");
    if (p != std::wstring::npos) {
        DWORD m = (DWORD)_wtoi(cmd.c_str() + p + 7) & 7;
        if (m) return m;
    }
    DWORD m = 0;
    if (cmd.find(L"/pinyin") != std::wstring::npos) m |= kModePinyin;
    if (cmd.find(L"/wubi86") != std::wstring::npos) m |= kModeWubi86;
    if (cmd.find(L"/wubi98") != std::wstring::npos) m |= kModeWubi98;
    return m ? m : (kModePinyin | kModeWubi86 | kModeWubi98);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR cmd, int) {
    typedef BOOL(WINAPI * SetDpiFn)(DPI_AWARENESS_CONTEXT);
    if (auto fn = (SetDpiFn)GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext"))
        fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    std::wstring c = cmd ? cmd : L"";
    for (auto& ch : c) ch = (wchar_t)towlower(ch);
    g_silent = c.find(L"/s") != std::wstring::npos;
    bool uninst = c.find(L"/uninstall") != std::wstring::npos;
    if (!IsAdmin()) { Msg(L"请以管理员身份运行安装程序。", MB_ICONERROR); return 1; }
    if (g_silent) {
        if (uninst) return PerformUninstall();
        std::wstring err;
        return PerformInstall(ParseSilentModes(c), err);
    }
    return RunWizard(hInst, uninst);
}

