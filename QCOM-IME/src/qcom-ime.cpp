// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause

// QCOM-IME - a minimal Pinyin IME built on the Text Services Framework (TSF).
// One source, built natively for x86 / x64 / ARM64.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <objidl.h>
#include <msctf.h>
#include <ctfutb.h>
#include <ctffunc.h>
#include <olectl.h>
#include <shlwapi.h>
#include <shellscalingapi.h>
#include <algorithm>
namespace Gdiplus { using std::min; using std::max; }  // gdiplus.h expects these; NOMINMAX removes the macros
#include <gdiplus.h>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

// {5B0A7F10-8C3E-4E5B-9D21-0A6C4E7D1A01}
static const CLSID CLSID_QCOM_IME = {0x5b0a7f10, 0x8c3e, 0x4e5b, {0x9d, 0x21, 0x0a, 0x6c, 0x4e, 0x7d, 0x1a, 0x01}};
// {5B0A7F10-8C3E-4E5B-9D21-0A6C4E7D1A02}
static const GUID GUID_QCOM_IMEProfile = {0x5b0a7f10, 0x8c3e, 0x4e5b, {0x9d, 0x21, 0x0a, 0x6c, 0x4e, 0x7d, 0x1a, 0x02}};
// {5B0A7F10-8C3E-4E5B-9D21-0A6C4E7D1A03}
static const GUID GUID_PK_Cycle = {0x5b0a7f10, 0x8c3e, 0x4e5b, {0x9d, 0x21, 0x0a, 0x6c, 0x4e, 0x7d, 0x1a, 0x03}};
// {5B0A7F10-8C3E-4E5B-9D21-0A6C4E7D1A04}
static const GUID GUID_PK_Cycle2 = {0x5b0a7f10, 0x8c3e, 0x4e5b, {0x9d, 0x21, 0x0a, 0x6c, 0x4e, 0x7d, 0x1a, 0x04}};
// {5B0A7F10-8C3E-4E5B-9D21-0A6C4E7D1A07}
static const GUID GUID_DispAttrInput = {0x5b0a7f10, 0x8c3e, 0x4e5b, {0x9d, 0x21, 0x0a, 0x6c, 0x4e, 0x7d, 0x1a, 0x07}};
// The system tray shows the language-bar item carrying this well-known GUID as the IME mode button.
static const GUID kLbiInputMode = {0x2c77a81e, 0x41cc, 0x4178, {0xa3, 0xa7, 0x5f, 0x8a, 0x98, 0x75, 0x68, 0xe6}};
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "shcore.lib")
static const wchar_t* kDesc = L"QCOM输入法";
static const wchar_t* kDescWubi86 = L"QCOM输入法 - 五笔86";
static const wchar_t* kDescWubi98 = L"QCOM输入法 - 五笔98";
static const LANGID kLang = 0x0804;  // zh-CN

#ifdef QCOM_IME_DEBUG_LOG
#include <stdio.h>
static void DbgLog(const char* fmt, long a = 0, long b = 0, long c = 0) {
    char path[MAX_PATH]; if (!GetEnvironmentVariableA("QCOM_IME_LOG", path, MAX_PATH)) return;
    FILE* f = fopen(path, "a"); if (!f) return; fprintf(f, fmt, a, b, c); fputc('\n', f); fclose(f);
}
#define DLOG(...) DbgLog(__VA_ARGS__)
#else
#define DLOG(...) ((void)0)
#endif
static HINSTANCE g_hInst;
static LONG g_dllRef;

// ---------------------------------------------------------------- dictionary
struct Entry { std::wstring text; int w; };
struct Cand { std::wstring text; int len; };

typedef std::map<std::string, std::vector<Entry>> Dict;
static Dict g_dict, g_wubi, g_wubi98;
static std::once_flag g_dictOnce, g_wubiOnce, g_wubi98Once, g_assocOnce;
static std::set<std::string> g_syllables;  // codes of the single characters in dict.txt
static std::unordered_map<std::wstring, std::wstring> g_assoc;  // text -> space separated likely continuations
static DWORD g_installedOverride = 0;  // non-zero in unit tests to simulate partial dictionary installations

static std::wstring ModuleDir() {
    wchar_t p[MAX_PATH];
    GetModuleFileNameW(g_hInst, p, MAX_PATH);
    PathRemoveFileSpecW(p);
    return p;
}

static bool HasData(const wchar_t* name) {
    std::wstring d = ModuleDir();
    return GetFileAttributesW((d + L"\\" + name).c_str()) != INVALID_FILE_ATTRIBUTES ||
           GetFileAttributesW((d + L"\\..\\" + name).c_str()) != INVALID_FILE_ATTRIBUTES;
}

// Bitmask of installed input schemes: bit 0 = Pinyin, bit 1 = Wubi 86, bit 2 = Wubi 98.
static DWORD InstalledModes() {
    if (g_installedOverride) return g_installedOverride & 7;
    DWORD m = (HasData(L"dict.txt") ? 1u : 0u) | (HasData(L"wubi.txt") ? 2u : 0u) | (HasData(L"wubi98.txt") ? 4u : 0u);
    return m ? m : 1u;
}

static int NormalizeMode(int m, DWORD mask) {
    if (m >= 0 && m <= 2 && (mask & (1u << m))) return m;
    for (int i = 0; i < 3; i++) if (mask & (1u << i)) return i;
    return 0;
}

static int NextInstalledMode(int cur, DWORD mask) {
    for (int step = 1; step <= 3; step++) {
        int k = (cur + step) % 3;
        if (mask & (1u << k)) return k;
    }
    return NormalizeMode(cur, mask);
}

static std::ifstream OpenData(const wchar_t* name) {
    std::wstring path = ModuleDir() + L"\\" + name;
    std::ifstream f(path.c_str(), std::ios::binary);
    if (!f.is_open()) {  // installed layout: <root>\dict.txt shared by <root>\<arch>\QCOM-IME.dll
        path = ModuleDir() + L"\\..\\" + name;
        f.open(path.c_str(), std::ios::binary);
    }
    return f;
}

static std::wstring Wide(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

static void LoadFile(const wchar_t* name, Dict& dict) {
    std::ifstream f = OpenData(name);
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t a = line.find('\t');
        if (a == std::string::npos) continue;
        size_t b = line.find('\t', a + 1);
        std::string py = line.substr(0, a);
        int w = b == std::string::npos ? 0 : atoi(line.c_str() + b + 1);
        std::wstring ws = Wide(line.substr(a + 1, b == std::string::npos ? std::string::npos : b - a - 1));
        if (&dict == &g_dict && ws.size() == 1) g_syllables.insert(py);
        dict[py].push_back({ws, w});
    }
    for (auto& kv : dict)
        std::stable_sort(kv.second.begin(), kv.second.end(), [](const Entry& x, const Entry& y) { return x.w > y.w; });
}

static Dict& Load(int mode) {
    if (mode == 2) { std::call_once(g_wubi98Once, [] { LoadFile(L"wubi98.txt", g_wubi98); }); return g_wubi98; }
    if (mode == 1) { std::call_once(g_wubiOnce, [] { LoadFile(L"wubi.txt", g_wubi); }); return g_wubi; }
    std::call_once(g_dictOnce, [] { LoadFile(L"dict.txt", g_dict); });
    return g_dict;
}

// Words likely to follow the committed text, keyed by its longest known tail.
static std::vector<std::wstring> Associate(const std::wstring& text) {
    std::call_once(g_assocOnce, [] {
        std::ifstream f = OpenData(L"assoc.txt");
        std::string line;
        while (std::getline(f, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            size_t t = line.find('\t');
            if (t != std::string::npos) g_assoc[Wide(line.substr(0, t))] = Wide(line.substr(t + 1));
        }
    });
    std::vector<std::wstring> out;
    for (size_t k = std::min(text.size(), (size_t)4); k && out.size() < 3; k--) {
        auto it = g_assoc.find(text.substr(text.size() - k));
        if (it == g_assoc.end()) continue;
        std::wistringstream ss(it->second);
        std::wstring w;
        while (out.size() < 9 && ss >> w)
            if (std::find(out.begin(), out.end(), w) == out.end()) out.push_back(w);
    }
    return out;
}

// "nihao" -> "ni'hao" for the candidate window; the fewest syllables win, longer leading ones on a tie.
static std::wstring Segment(const std::string& s) {
    Load(0);
    size_t n = s.size();
    std::vector<int> cost(n + 1, 0);
    std::vector<size_t> len(n + 1, 1);
    for (size_t i = n; i-- > 0;) {
        cost[i] = cost[i + 1] + 100;  // a letter that starts no syllable
        for (size_t L = std::min(n - i, (size_t)6); L >= 1; L--) {
            std::string part = s.substr(i, L);
            bool full = g_syllables.count(part) != 0, partial = false;
            if (!full && i + L == n) {
                auto it = g_syllables.lower_bound(part);
                partial = it != g_syllables.end() && it->compare(0, L, part) == 0;
            }
            if (!full && !partial) continue;
            int c = cost[i + L] + (full ? 10 : 11);
            if (c < cost[i]) { cost[i] = c; len[i] = L; }
        }
    }
    std::wstring out;
    for (size_t i = 0; i < n; i += len[i]) {
        if (i) out += L'\'';
        out.append(s.begin() + i, s.begin() + i + len[i]);
    }
    return out;
}

static DWORD UserSetting(const wchar_t* key, const wchar_t* name, DWORD fallback) {
    DWORD v = 0, sz = sizeof(v);
    return RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_DWORD, nullptr, &v, &sz) == ERROR_SUCCESS ? v : fallback;
}

static void Query(const std::string& buf, std::vector<Cand>& out, int mode = 0) {
    bool wubi = mode != 0;
    Dict& D = Load(mode);
    out.clear();
    if (buf.empty()) return;
    auto has = [&](const std::wstring& t) {
        for (auto& c : out) if (c.text == t) return true;
        return false;
    };
    // exact match of the whole buffer
    auto it = D.find(buf);
    if (it != D.end())
        for (auto& e : it->second) if (out.size() < 60 && !has(e.text)) out.push_back({e.text, (int)buf.size()});
    // completions of an unfinished syllable
    {
        std::vector<std::pair<const Entry*, int>> tmp;
        int keys = 0;
        for (auto p = D.lower_bound(buf); p != D.end() && p->first.compare(0, buf.size(), buf) == 0 && keys < 400; ++p, ++keys)
            if (p->first != buf)
                for (size_t i = 0; i < p->second.size() && i < 3; i++) tmp.push_back({&p->second[i], 0});
        std::stable_sort(tmp.begin(), tmp.end(), [](auto& a, auto& b) { return a.first->w > b.first->w; });
        int n = 0;
        for (auto& t : tmp) if (n < 30 && !has(t.first->text)) { out.push_back({t.first->text, (int)buf.size()}); n++; }
    }
    if (wubi) return;
    // shorter prefixes (commit part, keep composing the rest)
    for (size_t L = buf.size() - 1; L >= 1; L--) {
        auto q = D.find(buf.substr(0, L));
        if (q == D.end()) continue;
        int n = 0;
        for (auto& e : q->second) if (n < 8 && !has(e.text)) { out.push_back({e.text, (int)L}); n++; }
    }
}

// ---------------------------------------------------------------- candidate window
static const wchar_t* kCandClass = L"QcomImeCandWnd";

struct UiModel {
    std::wstring header, tag, badge;  // composition on the left, mode pill on the right; badge is the toast glyph
    std::vector<std::wstring> items;
    int sel = -1;
    bool numbered = true, paged = false, prev = false, next = false;
    bool compact = false;  // suggestions: compact draggable bar with no title text
    bool toast = false;    // mode-switch status pill
};

// Per-pixel-alpha popup: GDI+ draws the anti-aliased shapes and shadow, GDI draws the text (font fallback, ClearType).
class CandWnd {
public:
    HWND hwnd = nullptr;
    std::function<void(int)> onPick, onPage;
    std::function<void()> onExpire;

    // keepPlace: stay where the user dragged the previous list to
    void Show(const UiModel& model, RECT at, UINT hideAfterMs = 0, bool keepPlace = false) {
        Ensure();
        if (!hwnd) return;
        if (!keepPlace) pinned = false;
        life = hideAfterMs;
        KillTimer(hwnd, 1);
        if (hideAfterMs) SetTimer(hwnd, 1, hideAfterMs, nullptr);
        m = model; anchor = at; hover = kNone;
        Present();
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    void MoveTo(RECT at) {
        if (!Visible() || EqualRect(&at, &anchor)) return;
        anchor = at;
        Present();
    }
    bool Visible() const { return hwnd && IsWindowVisible(hwnd); }
    void Hide() {
        if (!hwnd) return;
        if (GetCapture() == hwnd) ReleaseCapture();
        ShowWindow(hwnd, SW_HIDE);
    }
    void Destroy() {
        if (hwnd) { DestroyWindow(hwnd); hwnd = nullptr; }
        FreeFonts();
        if (gdiplus) { Gdiplus::GdiplusShutdown(gdiplus); gdiplus = 0; }
    }

private:
    static const int kNone = -1, kPrev = -2, kNext = -3;
    UiModel m;
    RECT anchor = {}, prevRc = {}, nextRc = {};
    std::vector<RECT> itemRc;
    int hover = kNone;
    UINT life = 0;  // auto-hide delay
    bool pressed = false, dragging = false, pinned = false;
    POINT press = {}, pinPos = {};
    ULONG_PTR gdiplus = 0;
    UINT dpi = 0;
    HFONT fText = nullptr, fBold = nullptr, fSmall = nullptr, fHead = nullptr, fNum = nullptr, fTiny = nullptr;

    void Ensure() {
        if (hwnd) return;
        Gdiplus::GdiplusStartupInput in;
        if (!gdiplus && Gdiplus::GdiplusStartup(&gdiplus, &in, nullptr) != Gdiplus::Ok) return;
        WNDCLASSEXW wc = {sizeof(wc)};
        wc.lpfnWndProc = Proc;
        wc.hInstance = g_hInst;
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.lpszClassName = kCandClass;
        wc.style = CS_IME;
        RegisterClassExW(&wc);
        hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, kCandClass, L"", WS_POPUP,
                               0, 0, 1, 1, nullptr, nullptr, g_hInst, this);
    }
    int S(int v) const { return MulDiv(v, dpi, 96); }
    void FreeFonts() {
        for (HFONT* f : {&fText, &fBold, &fSmall, &fHead, &fNum, &fTiny}) if (*f) { DeleteObject(*f); *f = nullptr; }
        dpi = 0;
    }
    void EnsureFonts(HMONITOR mon) {
        UINT x = 96, y = 96;
        if (FAILED(GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &x, &y))) x = 96;
        if (x == dpi) return;
        FreeFonts();
        dpi = x;
        auto make = [&](int px, int weight = FW_NORMAL) {
            return CreateFontW(-S(px), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft YaHei UI");
        };
        fText = make(17); fBold = make(17, FW_SEMIBOLD);
        fSmall = make(14); fHead = make(14, FW_SEMIBOLD);
        fNum = make(12); fTiny = make(11);
    }
    static SIZE Measure(HDC dc, HFONT f, const std::wstring& t) {
        SIZE s = {0, 0};
        SelectObject(dc, f);
        GetTextExtentPoint32W(dc, t.c_str(), (int)t.size(), &s);
        return s;
    }
    static void Text(HDC dc, HFONT f, COLORREF color, RECT rc, const std::wstring& t, UINT align = DT_LEFT) {
        SelectObject(dc, f);
        SetTextColor(dc, color);
        DrawTextW(dc, t.c_str(), (int)t.size(), &rc, align | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_NOCLIP);
    }
    static std::wstring Shorten(const std::wstring& t) {
        const size_t kMax = 12;
        if (t.size() <= kMax) return t;
        size_t n = kMax - 1;
        if (t[n - 1] >= 0xD800 && t[n - 1] <= 0xDBFF) n--;  // keep surrogate pairs whole
        return t.substr(0, n) + L"…";
    }
    static void AddRound(Gdiplus::GraphicsPath& path, Gdiplus::RectF r, float radius) {
        float d = radius * 2;
        path.AddArc(r.X, r.Y, d, d, 180, 90);
        path.AddArc(r.GetRight() - d, r.Y, d, d, 270, 90);
        path.AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0, 90);
        path.AddArc(r.X, r.GetBottom() - d, d, d, 90, 90);
        path.CloseFigure();
    }
    static void FillRound(Gdiplus::Graphics& g, const RECT& rc, int radius, Gdiplus::Color color) {
        Gdiplus::GraphicsPath path;
        AddRound(path, Gdiplus::RectF((float)rc.left, (float)rc.top, (float)(rc.right - rc.left), (float)(rc.bottom - rc.top)), (float)radius);
        Gdiplus::SolidBrush brush(color);
        g.FillPath(&brush, &path);
    }

    static void StrokeRound(Gdiplus::Graphics& g, const RECT& rc, int radius, Gdiplus::Color color, float w = 1.0f) {
        Gdiplus::GraphicsPath path;
        AddRound(path, Gdiplus::RectF((float)rc.left + 0.5f, (float)rc.top + 0.5f, (float)(rc.right - rc.left) - 1.0f, (float)(rc.bottom - rc.top) - 1.0f), (float)radius);
        Gdiplus::Pen pen(color, w);
        g.DrawPath(&pen, &path);
    }
    static void DrawChevron(Gdiplus::Graphics& g, const RECT& rc, bool right, Gdiplus::Color color, float stroke) {
        float cx = (rc.left + rc.right) * 0.5f, cy = (rc.top + rc.bottom) * 0.5f;
        float h = (rc.bottom - rc.top) * 0.20f, w = h * 0.58f;
        float dir = right ? 1.0f : -1.0f;
        Gdiplus::Pen pen(color, stroke);
        pen.SetStartCap(Gdiplus::LineCapRound);
        pen.SetEndCap(Gdiplus::LineCapRound);
        pen.SetLineJoin(Gdiplus::LineJoinRound);
        Gdiplus::PointF pts[3] = {{cx - dir * w * 0.5f, cy - h}, {cx + dir * w * 0.6f, cy}, {cx - dir * w * 0.5f, cy + h}};
        g.DrawLines(&pen, pts, 3);
    }

    void Present() {
        POINT at = pinned ? pinPos : POINT{anchor.left, anchor.bottom};
        HMONITOR mon = MonitorFromPoint(at, MONITOR_DEFAULTTONEAREST);
        EnsureFonts(mon);

        const wchar_t* themeKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
        bool dark = UserSetting(themeKey, L"AppsUseLightTheme", 1) == 0;
        DWORD abgr = UserSetting(L"Software\\Microsoft\\Windows\\DWM", L"AccentColor", 0xFFD96B16);
        BYTE ar = GetRValue(abgr), ag = GetGValue(abgr), ab = GetBValue(abgr);
        int lum = ar * 299 + ag * 587 + ab * 114;
        if (lum > 175000 || lum < 35000) { ar = 22; ag = 107; ab = 217; }
        BYTE dr = (BYTE)std::min(255, ar + 52), dg = (BYTE)std::min(255, ag + 56), db = (BYTE)std::min(255, ab + 48);

        using Gdiplus::Color;
        Color card = dark ? Color(255, 34, 36, 42) : Color(255, 252, 253, 255);
        Color border = dark ? Color(255, 62, 66, 76) : Color(255, 216, 222, 232);
        Color innerHi = dark ? Color(24, 255, 255, 255) : Color(220, 255, 255, 255);
        Color line = dark ? Color(255, 50, 54, 64) : Color(255, 235, 239, 245);
        Color selBg = dark ? Color(68, dr, dg, db) : Color(30, ar, ag, ab);
        Color hoverBg = dark ? Color(255, 50, 53, 62) : Color(255, 239, 243, 249);
        Color accentBar = dark ? Color(255, dr, dg, db) : Color(255, ar, ag, ab);
        Color pillBg = dark ? Color(48, dr, dg, db) : Color(24, ar, ag, ab);

        COLORREF text = dark ? RGB(242, 244, 248) : RGB(26, 30, 38);
        COLORREF selText = dark ? RGB(255, 255, 255) : RGB(14, 22, 36);
        COLORREF dim = dark ? RGB(150, 156, 168) : RGB(122, 130, 144);
        COLORREF head = dark ? RGB(236, 240, 246) : RGB(32, 38, 48);
        COLORREF accentText = dark ? RGB(dr, dg, db) : RGB(ar, ag, ab);

        HDC screen = GetDC(nullptr);
        HDC dc = CreateCompatibleDC(screen);
        HGDIOBJ oldFont = GetCurrentObject(dc, OBJ_FONT);

        // ---- layout, in card coordinates shifted by the shadow margin
        const bool compact = m.compact, toast = m.toast;
        const int margin = S(compact ? 10 : 12), radius = S(compact ? 9 : 10), pad = S(6);
        const bool hasHeader = !compact && !toast && (!m.header.empty() || !m.tag.empty());
        const int rowTop = margin + (compact ? S(3) : toast ? S(5) : hasHeader ? S(34) : pad);
        const int rowH = S(compact ? 24 : toast ? 26 : 32);
        const int edge = S(compact ? 7 : 10);
        const HFONT itemFont = compact ? fSmall : fText;
        const HFONT itemSelFont = compact ? fHead : fBold;
        const HFONT numFont = compact ? fTiny : fNum;

        int x = margin + pad;
        int gripDividerX = 0;
        RECT toastBadgeRc = {}, tagPillRc = {};
        if (compact) {  // subtle drag grip + hairline divider, no label text
            gripDividerX = x + S(10);
            x = gripDividerX + S(5);
        } else if (toast && !m.badge.empty()) {
            int bs = S(20);
            toastBadgeRc = {x + S(3), rowTop + (rowH - bs) / 2, x + S(3) + bs, rowTop + (rowH - bs) / 2 + bs};
            x = toastBadgeRc.right + S(1);
        }

        itemRc.clear();
        std::vector<std::wstring> shown;
        std::vector<int> numW;
        for (size_t i = 0; i < m.items.size(); i++) {
            shown.push_back(Shorten(m.items[i]));
            bool isSel = (int)i == m.sel;
            int lead = (!compact && isSel) ? S(5) : 0;  // room for the left accent bar on the highlighted item
            numW.push_back(m.numbered ? Measure(dc, numFont, std::to_wstring(i + 1)).cx + S(compact ? 3 : 5) : 0);
            int tw = Measure(dc, toast ? fHead : (isSel ? itemSelFont : itemFont), shown[i]).cx;
            int w = edge + lead + numW[i] + tw + edge;
            itemRc.push_back({x, rowTop, x + w, rowTop + rowH});
            x += w + S(compact ? 2 : 3);
        }
        SetRectEmpty(&prevRc); SetRectEmpty(&nextRc);
        if (m.paged) {
            prevRc = {x + S(4), rowTop + S(3), x + S(26), rowTop + rowH - S(3)};
            nextRc = {prevRc.right + S(2), rowTop + S(3), prevRc.right + S(24), rowTop + rowH - S(3)};
            x = nextRc.right;
        }
        int headTextW = hasHeader ? Measure(dc, fHead, m.header).cx : 0;
        int tagTextW = (hasHeader && !m.tag.empty()) ? Measure(dc, fTiny, m.tag).cx + S(14) : 0;
        int headerW = hasHeader ? headTextW + tagTextW + S(36) : 0;
        int cardW = compact ? x - margin + S(4) : toast ? x - margin + S(6) : std::max(std::max(x - margin + pad, headerW + 2 * pad), S(84));
        int cardH = compact ? S(30) : toast ? S(36) : rowTop - margin + (m.items.empty() ? 0 : rowH + pad);
        int width = cardW + 2 * margin, height = cardH + 2 * margin;
        RECT cardRc = {margin, margin, margin + cardW, margin + cardH};
        if (m.paged) {
            int shift = cardRc.right - pad - nextRc.right;
            OffsetRect(&prevRc, shift, 0);
            OffsetRect(&nextRc, shift, 0);
        }
        if (hasHeader && !m.tag.empty()) {
            int ph = S(18), py = margin + S(7);
            tagPillRc = {cardRc.right - pad - S(4) - tagTextW, py, cardRc.right - pad - S(4), py + ph};
        }

        BITMAPINFO bi = {};
        bi.bmiHeader = {sizeof(bi.bmiHeader), width, -height, 1, 32, BI_RGB};
        void* bits = nullptr;
        HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!bmp) { DeleteDC(dc); ReleaseDC(nullptr, screen); return; }
        HGDIOBJ oldBmp = SelectObject(dc, bmp);
        {
            Gdiplus::Bitmap surface(width, height, width * 4, PixelFormat32bppPARGB, (BYTE*)bits);
            Gdiplus::Graphics g(&surface);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
            int shSteps = std::max(1, margin - S(2));
            for (int i = shSteps; i > 0; i--) {  // smooth quadratic falloff drop shadow
                RECT r = cardRc;
                InflateRect(&r, i, i);
                OffsetRect(&r, 0, S(2) + (shSteps - i) / 4);
                float t = (float)(shSteps - i + 1) / (float)shSteps;
                BYTE a = (BYTE)std::max(1.0f, (dark ? 11.0f : 5.5f) * t * t);
                FillRound(g, r, radius + i, Color(a, 0, 0, 0));
            }
            FillRound(g, cardRc, radius, border);
            RECT inner = cardRc;
            InflateRect(&inner, -1, -1);
            FillRound(g, inner, std::max(1, radius - 1), card);
            StrokeRound(g, inner, std::max(1, radius - 1), innerHi);

            if (hasHeader && !m.items.empty()) {
                Gdiplus::SolidBrush b(line);
                g.FillRectangle(&b, (INT)cardRc.left + S(10), (INT)margin + S(30), cardW - S(20), std::max(1, S(1)));
            }
            if (hasHeader && !m.header.empty()) {  // subtle composition caret bar right after the code
                Gdiplus::SolidBrush caret(accentBar);
                int cx = cardRc.left + pad + S(9) + headTextW + S(3);
                g.FillRectangle(&caret, (INT)cx, (INT)(margin + S(9)), std::max(2, S(2)), S(14));
            }
            if (hasHeader && !m.tag.empty()) FillRound(g, tagPillRc, S(9), pillBg);

            for (size_t i = 0; i < itemRc.size(); i++) {
                if ((int)i == m.sel) {
                    FillRound(g, itemRc[i], S(6), selBg);
                    if (!compact) {  // Fluent-style left accent pill
                        int bw = std::max(3, S(3)), bh = S(14);
                        RECT bar = {itemRc[i].left + S(4), (itemRc[i].top + itemRc[i].bottom - bh) / 2,
                                    itemRc[i].left + S(4) + bw, (itemRc[i].top + itemRc[i].bottom + bh) / 2};
                        FillRound(g, bar, bw / 2, accentBar);
                    }
                } else if ((int)i == hover && !toast) {
                    FillRound(g, itemRc[i], S(6), compact ? selBg : hoverBg);
                }
            }
            if (compact) {
                Gdiplus::SolidBrush dot(dark ? Color(255, 108, 114, 126) : Color(255, 184, 192, 204));
                for (int col = 0; col < 2; col++)
                    for (int row = 0; row < 3; row++)
                        g.FillEllipse(&dot, (INT)(margin + pad + S(1) + col * S(4)),
                                      (INT)(rowTop + rowH / 2 - S(5) + row * S(4)), (INT)S(2), (INT)S(2));
                Gdiplus::SolidBrush divider(line);
                g.FillRectangle(&divider, (INT)gripDividerX, rowTop + S(5), std::max(1, S(1)), rowH - S(10));
            }
            if (toast && !m.badge.empty()) {
                Gdiplus::SolidBrush b(accentBar);
                g.FillEllipse(&b, (INT)toastBadgeRc.left, (INT)toastBadgeRc.top,
                              (INT)(toastBadgeRc.right - toastBadgeRc.left), (INT)(toastBadgeRc.bottom - toastBadgeRc.top));
                g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
                Gdiplus::FontFamily fam(L"Microsoft YaHei UI");
                Gdiplus::Font bf(&fam, (Gdiplus::REAL)S(11), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
                Gdiplus::StringFormat sf(Gdiplus::StringFormat::GenericTypographic());
                sf.SetAlignment(Gdiplus::StringAlignmentCenter);
                sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
                Gdiplus::SolidBrush wb(Color(255, 255, 255, 255));
                Gdiplus::RectF br((float)toastBadgeRc.left, (float)toastBadgeRc.top + S(1) * 0.4f,
                                  (float)(toastBadgeRc.right - toastBadgeRc.left), (float)(toastBadgeRc.bottom - toastBadgeRc.top));
                g.DrawString(m.badge.c_str(), -1, &bf, br, &sf, &wb);
            }
            if (m.paged) {
                if (hover == kPrev && m.prev) FillRound(g, prevRc, S(5), hoverBg);
                if (hover == kNext && m.next) FillRound(g, nextRc, S(5), hoverBg);
                Color cPrev = m.prev ? (dark ? Color(255, 210, 216, 226) : Color(255, 72, 80, 94)) : (dark ? Color(255, 76, 80, 90) : Color(255, 200, 206, 214));
                Color cNext = m.next ? (dark ? Color(255, 210, 216, 226) : Color(255, 72, 80, 94)) : (dark ? Color(255, 76, 80, 90) : Color(255, 200, 206, 214));
                float sw = std::max(1.4f, S(15) * 0.1f);
                DrawChevron(g, prevRc, false, cPrev, sw);
                DrawChevron(g, nextRc, true, cNext, sw);
            }
        }
        GdiFlush();
        SetBkMode(dc, TRANSPARENT);
        if (hasHeader) {
            RECT h = {cardRc.left + pad + S(9), margin + S(4), cardRc.right - pad - S(6), margin + S(28)};
            Text(dc, fHead, head, h, m.header);
            if (!m.tag.empty()) Text(dc, fTiny, accentText, tagPillRc, m.tag, DT_CENTER);
        }
        for (size_t i = 0; i < itemRc.size(); i++) {
            bool on = (int)i == m.sel;
            RECT r = itemRc[i];
            r.left += edge + ((!compact && on) ? S(5) : 0);
            if (m.numbered) Text(dc, numFont, (on || (compact && (int)i == hover)) ? accentText : dim, r, std::to_wstring(i + 1));
            r.left += numW[i];
            Text(dc, toast ? fHead : (on ? itemSelFont : itemFont), on ? selText : text, r, shown[i]);
        }
        GdiFlush();
        // GDI ClearType clears the alpha byte where glyphs touch; restore full opacity strictly inside the rounded card.
        const int rIn = std::max(1, radius - 1);
        for (int py = cardRc.top + 1; py < cardRc.bottom - 1; py++) {
            int dy = py < cardRc.top + rIn ? (cardRc.top + rIn - py) : py >= cardRc.bottom - rIn ? (py - (cardRc.bottom - 1 - rIn)) : 0;
            for (int px = cardRc.left + 1; px < cardRc.right - 1; px++) {
                int dx = px < cardRc.left + rIn ? (cardRc.left + rIn - px) : px >= cardRc.right - rIn ? (px - (cardRc.right - 1 - rIn)) : 0;
                if (dx && dy && dx * dx + dy * dy > (rIn - 1) * (rIn - 1)) continue;
                ((DWORD*)bits)[py * width + px] |= 0xFF000000;
            }
        }

        MONITORINFO mi = {sizeof(mi)};
        GetMonitorInfo(mon, &mi);
        POINT pos = {anchor.left - S(12), anchor.bottom + S(5)};
        pos.x = std::max(mi.rcWork.left, std::min(pos.x, mi.rcWork.right - cardW));
        if (pos.y + cardH > mi.rcWork.bottom) pos.y = anchor.top - cardH - S(5);
        if (pinned) {  // where the user left it, pulled back inside the screen
            pos.x = std::max(mi.rcWork.left, std::min(pinPos.x + margin, mi.rcWork.right - cardW));
            pos.y = std::max(mi.rcWork.top, std::min(pinPos.y + margin, mi.rcWork.bottom - cardH));
        }
        pos.x -= margin; pos.y -= margin;
        SIZE size = {width, height};
        POINT src = {0, 0};
        BLENDFUNCTION blend = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        UpdateLayeredWindow(hwnd, screen, &pos, &size, dc, &src, 0, &blend, ULW_ALPHA);

        SelectObject(dc, oldFont);
        SelectObject(dc, oldBmp);
        DeleteObject(bmp);
        DeleteDC(dc);
        ReleaseDC(nullptr, screen);
    }

    int HitTest(LPARAM l) const {
        POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        for (size_t i = 0; i < itemRc.size(); i++) if (PtInRect(&itemRc[i], p)) return (int)i;
        if (m.paged && m.prev && PtInRect(&prevRc, p)) return kPrev;
        if (m.paged && m.next && PtInRect(&nextRc, p)) return kNext;
        return kNone;
    }

    // Client coordinates of the pressed point stay under the pointer. Small jitter is still a click.
    void Drag(LPARAM l) {
        const int dx = GET_X_LPARAM(l) - press.x, dy = GET_Y_LPARAM(l) - press.y;
        if (!dragging && abs(dx) < GetSystemMetrics(SM_CXDRAG) && abs(dy) < GetSystemMetrics(SM_CYDRAG)) return;
        RECT r;
        GetWindowRect(hwnd, &r);
        dragging = pinned = true;
        pinPos = {r.left + dx, r.top + dy};
        SetWindowPos(hwnd, nullptr, pinPos.x, pinPos.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }

    static LRESULT CALLBACK Proc(HWND h, UINT msg, WPARAM w, LPARAM l) {
        if (msg == WM_NCCREATE) SetWindowLongPtr(h, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCT*)l)->lpCreateParams);
        CandWnd* self = (CandWnd*)GetWindowLongPtr(h, GWLP_USERDATA);
        if (self) switch (msg) {
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_TIMER:
            KillTimer(h, 1);
            ShowWindow(h, SW_HIDE);
            if (self->onExpire) self->onExpire();
            return 0;
        case WM_SETCURSOR: {
            if (!self->m.compact) break;
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(h, &p);
            SetCursor(LoadCursor(nullptr, self->HitTest(MAKELPARAM(p.x, p.y)) >= 0 ? IDC_HAND : IDC_SIZEALL));
            return TRUE;
        }
        case WM_LBUTTONDOWN:
            if (self->m.compact) {
                self->pressed = true;
                self->press = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
                KillTimer(h, 1);
                SetCapture(h);
            }
            return 0;
        case WM_CAPTURECHANGED:
            if (self->pressed) { self->pressed = self->dragging = false; SetTimer(h, 1, self->life, nullptr); }
            return 0;
        case WM_MOUSEMOVE:
        case WM_MOUSELEAVE: {
            if (msg == WM_MOUSEMOVE && self->pressed) { self->Drag(l); return 0; }
            // suggestions do not expire under the pointer
            if (self->m.compact && !self->pressed) {
                if (msg == WM_MOUSEMOVE) KillTimer(h, 1);
                else SetTimer(h, 1, self->life, nullptr);
            }
            int hit = msg == WM_MOUSEMOVE ? self->HitTest(l) : kNone;
            if (msg == WM_MOUSEMOVE) { TRACKMOUSEEVENT t = {sizeof(t), TME_LEAVE, h, 0}; TrackMouseEvent(&t); }
            if (hit != self->hover) { self->hover = hit; self->Present(); }
            return 0;
        }
        case WM_LBUTTONUP: {  // the callbacks re-render the window, so nothing may follow them
            const bool moved = self->dragging;
            if (GetCapture() == h) ReleaseCapture();
            if (moved) return 0;
            int hit = self->HitTest(l);
            if (hit >= 0 && self->onPick) self->onPick(hit);
            else if ((hit == kPrev || hit == kNext) && self->onPage) self->onPage(hit == kPrev ? -1 : 1);
            return 0;
        }
        case WM_MOUSEWHEEL:
            if (self->m.paged && self->onPage) self->onPage(GET_WHEEL_DELTA_WPARAM(w) < 0 ? 1 : -1);
            return 0;
        }
        return DefWindowProc(h, msg, w, l);
    }
};

// ---------------------------------------------------------------- composition underline
class DispAttrInfo : public ITfDisplayAttributeInfo {
    LONG ref = 1;
public:
    DispAttrInfo() { InterlockedIncrement(&g_dllRef); }
    ~DispAttrInfo() { InterlockedDecrement(&g_dllRef); }
    STDMETHODIMP QueryInterface(REFIID r, void** pp) override {
        if (r == IID_IUnknown || r == IID_ITfDisplayAttributeInfo) { *pp = this; AddRef(); return S_OK; }
        *pp = nullptr; return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&ref); }
    STDMETHODIMP_(ULONG) Release() override { LONG r = InterlockedDecrement(&ref); if (!r) delete this; return r; }
    STDMETHODIMP GetGUID(GUID* g) override { *g = GUID_DispAttrInput; return S_OK; }
    STDMETHODIMP GetDescription(BSTR* s) override { *s = SysAllocString(L"QCOM-IME input"); return *s ? S_OK : E_OUTOFMEMORY; }
    STDMETHODIMP GetAttributeInfo(TF_DISPLAYATTRIBUTE* a) override {
        *a = {{TF_CT_NONE}, {TF_CT_NONE}, TF_LS_SOLID, FALSE, {TF_CT_NONE}, TF_ATTR_INPUT};
        return S_OK;
    }
    STDMETHODIMP SetAttributeInfo(const TF_DISPLAYATTRIBUTE*) override { return E_NOTIMPL; }
    STDMETHODIMP Reset() override { return S_OK; }
};

class DispAttrEnum : public IEnumTfDisplayAttributeInfo {
    LONG ref = 1;
    ULONG pos = 0;
public:
    DispAttrEnum() { InterlockedIncrement(&g_dllRef); }
    ~DispAttrEnum() { InterlockedDecrement(&g_dllRef); }
    STDMETHODIMP QueryInterface(REFIID r, void** pp) override {
        if (r == IID_IUnknown || r == IID_IEnumTfDisplayAttributeInfo) { *pp = this; AddRef(); return S_OK; }
        *pp = nullptr; return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&ref); }
    STDMETHODIMP_(ULONG) Release() override { LONG r = InterlockedDecrement(&ref); if (!r) delete this; return r; }
    STDMETHODIMP Clone(IEnumTfDisplayAttributeInfo** pp) override {
        DispAttrEnum* e = new DispAttrEnum(); e->pos = pos; *pp = e; return S_OK;
    }
    STDMETHODIMP Next(ULONG n, ITfDisplayAttributeInfo** out, ULONG* fetched) override {
        ULONG got = 0;
        if (n && !pos) { out[0] = new DispAttrInfo(); pos = got = 1; }
        if (fetched) *fetched = got;
        return got == n ? S_OK : S_FALSE;
    }
    STDMETHODIMP Reset() override { pos = 0; return S_OK; }
    STDMETHODIMP Skip(ULONG n) override { if (n) pos = 1; return S_OK; }
};

// ---------------------------------------------------------------- tray mode button
enum { kCmdLang = 1, kCmdPinyin = 11, kCmdWubi86 = 12, kCmdWubi98 = 13, kCmdAssoc = 20 };
struct ModeState { bool chinese; int mode; bool assoc; DWORD installed; };

class ModeButton : public ITfLangBarItemButton, public ITfSource {
    LONG ref = 1;
    ITfLangBarItemSink* sink = nullptr;
public:
    std::function<ModeState()> state;
    std::function<void(UINT)> command;
    std::function<HWND()> menuOwner;
    ModeButton() { InterlockedIncrement(&g_dllRef); }
    ~ModeButton() { InterlockedDecrement(&g_dllRef); }

    void Update() { if (sink) sink->OnUpdate(TF_LBI_ICON | TF_LBI_TEXT | TF_LBI_TOOLTIP); }
    void Detach() { state = nullptr; command = nullptr; menuOwner = nullptr; }

    STDMETHODIMP QueryInterface(REFIID r, void** pp) override {
        if (r == IID_IUnknown || r == IID_ITfLangBarItem || r == IID_ITfLangBarItemButton) *pp = static_cast<ITfLangBarItemButton*>(this);
        else if (r == IID_ITfSource) *pp = static_cast<ITfSource*>(this);
        else { *pp = nullptr; return E_NOINTERFACE; }
        AddRef(); return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&ref); }
    STDMETHODIMP_(ULONG) Release() override { LONG r = InterlockedDecrement(&ref); if (!r) delete this; return r; }

    STDMETHODIMP GetInfo(TF_LANGBARITEMINFO* i) override {
        i->clsidService = CLSID_QCOM_IME;
        i->guidItem = kLbiInputMode;
        i->dwStyle = TF_LBI_STYLE_BTN_BUTTON | TF_LBI_STYLE_SHOWNINTRAY;
        i->ulSort = 0;
        lstrcpynW(i->szDescription, L"QCOM输入法 中/英", ARRAYSIZE(i->szDescription));
        return S_OK;
    }
    STDMETHODIMP GetStatus(DWORD* s) override { *s = 0; return S_OK; }
    STDMETHODIMP Show(BOOL) override { return E_NOTIMPL; }
    STDMETHODIMP GetTooltipString(BSTR* s) override {
        *s = SysAllocString(L"QCOM输入法：单击切换中/英文，右键打开菜单");
        return *s ? S_OK : E_OUTOFMEMORY;
    }
    STDMETHODIMP OnClick(TfLBIClick click, POINT pt, const RECT*) override {
        if (!command) return S_OK;
        if (click == TF_LBI_CLK_LEFT) { command(kCmdLang); return S_OK; }
        HWND owner = menuOwner ? menuOwner() : nullptr;
        if (!owner) return S_OK;
        HMENU menu = CreatePopupMenu();
        ModeState st = state();
        for (auto& i : Items(st)) {
            if (!i.id) AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            else if (i.radio) AppendMenuW(menu, MF_STRING | (i.checked ? MF_CHECKED : 0), i.id, i.text);
            else AppendMenuW(menu, i.checked ? MF_CHECKED : MF_UNCHECKED, i.id, i.text);
        }
        CheckMenuRadioItem(menu, kCmdPinyin, kCmdWubi98, kCmdPinyin + st.mode, MF_BYCOMMAND);
        UINT id = (UINT)TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_BOTTOMALIGN, pt.x, pt.y, owner, nullptr);
        DestroyMenu(menu);
        if (id && command) command(id);
        return S_OK;
    }
    STDMETHODIMP InitMenu(ITfMenu* menu) override {
        if (!state) return E_FAIL;
        for (auto& i : Items(state()))
            menu->AddMenuItem(i.id, !i.id ? TF_LBMENUF_SEPARATOR : i.checked ? (i.radio ? TF_LBMENUF_RADIOCHECKED : TF_LBMENUF_CHECKED) : 0,
                              nullptr, nullptr, i.text, (ULONG)wcslen(i.text), nullptr);
        return S_OK;
    }
    STDMETHODIMP OnMenuSelect(UINT id) override { if (command) command(id); return S_OK; }
    STDMETHODIMP GetIcon(HICON* out) override {
        if (!state) return E_FAIL;
        ModeState st = state();
        *out = Glyph(!st.chinese ? L"英" : st.mode ? L"五" : L"中", st.chinese);
        return *out ? S_OK : E_FAIL;
    }
    STDMETHODIMP GetText(BSTR* s) override {
        ModeState st = state ? state() : ModeState{true, 0, true, 7};
        *s = SysAllocString(st.chinese ? L"中文" : L"英文");
        return *s ? S_OK : E_OUTOFMEMORY;
    }

    STDMETHODIMP AdviseSink(REFIID r, IUnknown* punk, DWORD* cookie) override {
        if (r != IID_ITfLangBarItemSink) return CONNECT_E_CANNOTCONNECT;
        if (sink) return CONNECT_E_ADVISELIMIT;
        if (FAILED(punk->QueryInterface(IID_ITfLangBarItemSink, (void**)&sink))) return E_NOINTERFACE;
        *cookie = 1;
        return S_OK;
    }
    STDMETHODIMP UnadviseSink(DWORD cookie) override {
        if (cookie != 1 || !sink) return CONNECT_E_NOCONNECTION;
        sink->Release(); sink = nullptr;
        return S_OK;
    }

private:
    struct Item { UINT id; const wchar_t* text; bool checked; bool radio; };
    static std::vector<Item> Items(const ModeState& s) {
        std::vector<Item> out = {{kCmdLang, L"中文输入\tShift", s.chinese, false}, {0, L"", false, false}};
        int count = ((s.installed & 1) ? 1 : 0) + ((s.installed & 2) ? 1 : 0) + ((s.installed & 4) ? 1 : 0);
        bool first = true;
        auto add = [&](int m, UINT id, const wchar_t* name, const wchar_t* withHint) {
            if (!(s.installed & (1u << m))) return;
            out.push_back({id, (first && count > 1) ? withHint : name, s.mode == m, true});
            first = false;
        };
        add(0, kCmdPinyin, L"拼音输入", L"拼音输入\tCtrl+~");
        add(1, kCmdWubi86, L"五笔 86 版", L"五笔 86 版\tCtrl+~");
        add(2, kCmdWubi98, L"五笔 98 版", L"五笔 98 版\tCtrl+~");
        out.push_back({0, L"", false, false});
        out.push_back({kCmdAssoc, L"词语联想", s.assoc, false});
        return out;
    }
    // High-DPI anti-aliased badge icon for the taskbar tray: filled accent badge in Chinese mode, crisp outlined badge in English mode.
    static HICON Glyph(const wchar_t* ch, bool active) {
        int n = std::max(16, GetSystemMetrics(SM_CXSMICON));
        bool lightBar = UserSetting(L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"SystemUsesLightTheme", 0) != 0;
        ULONG_PTR tok = 0;
        Gdiplus::GdiplusStartupInput gsi;
        if (Gdiplus::GdiplusStartup(&tok, &gsi, nullptr) != Gdiplus::Ok) return nullptr;
        BITMAPINFO bi = {};
        bi.bmiHeader = {sizeof(bi.bmiHeader), n, -n, 1, 32, BI_RGB};
        DWORD* px = nullptr;
        HBITMAP color = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, (void**)&px, nullptr, 0);
        if (!color) { Gdiplus::GdiplusShutdown(tok); return nullptr; }
        {
            Gdiplus::Bitmap surface(n, n, n * 4, PixelFormat32bppPARGB, (BYTE*)px);
            Gdiplus::Graphics g(&surface);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
            float pad = std::max(1.0f, n * 0.06f);
            Gdiplus::RectF box(pad, pad, n - pad * 2.0f, n - pad * 2.0f);
            float rad = std::max(2.5f, n * 0.22f);
            Gdiplus::GraphicsPath path;
            float d = rad * 2.0f;
            path.AddArc(box.X, box.Y, d, d, 180, 90);
            path.AddArc(box.GetRight() - d, box.Y, d, d, 270, 90);
            path.AddArc(box.GetRight() - d, box.GetBottom() - d, d, d, 0, 90);
            path.AddArc(box.X, box.GetBottom() - d, d, d, 90, 90);
            path.CloseFigure();
            Gdiplus::Color fg;
            if (active) {
                Gdiplus::SolidBrush fill(lightBar ? Gdiplus::Color(255, 22, 107, 217) : Gdiplus::Color(255, 56, 132, 244));
                g.FillPath(&fill, &path);
                fg = Gdiplus::Color(255, 255, 255, 255);
            } else {
                Gdiplus::Color stroke = lightBar ? Gdiplus::Color(215, 44, 50, 62) : Gdiplus::Color(225, 232, 236, 244);
                Gdiplus::Pen pen(stroke, std::max(1.2f, n * 0.08f));
                g.DrawPath(&pen, &path);
                fg = lightBar ? Gdiplus::Color(255, 32, 38, 48) : Gdiplus::Color(255, 242, 245, 250);
            }
            Gdiplus::FontFamily fam(L"Microsoft YaHei UI");
            Gdiplus::Font font(&fam, n * 0.62f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
            Gdiplus::StringFormat fmt(Gdiplus::StringFormat::GenericTypographic());
            fmt.SetAlignment(Gdiplus::StringAlignmentCenter);
            fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            Gdiplus::SolidBrush tb(fg);
            Gdiplus::RectF textBox(0, n * 0.02f, (float)n, (float)n);
            g.DrawString(ch, 1, &font, textBox, &fmt, &tb);
        }
        Gdiplus::GdiplusShutdown(tok);
        std::vector<BYTE> zero(((n + 15) / 16) * 2 * n, 0);
        HBITMAP mask = CreateBitmap(n, n, 1, 1, zero.data());
        ICONINFO ii = {TRUE, 0, 0, mask, color};
        HICON icon = CreateIconIndirect(&ii);
        DeleteObject(mask); DeleteObject(color);
        return icon;
    }
};

// ---------------------------------------------------------------- edit session helper
class EditSession : public ITfEditSession {
    LONG ref = 1;
    std::function<HRESULT(TfEditCookie)> fn;
public:
    explicit EditSession(std::function<HRESULT(TfEditCookie)> f) : fn(std::move(f)) {}
    STDMETHODIMP QueryInterface(REFIID r, void** pp) override {
        if (r == IID_IUnknown || r == IID_ITfEditSession) { *pp = this; AddRef(); return S_OK; }
        *pp = nullptr; return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&ref); }
    STDMETHODIMP_(ULONG) Release() override { LONG r = InterlockedDecrement(&ref); if (!r) delete this; return r; }
    STDMETHODIMP DoEditSession(TfEditCookie ec) override { return fn(ec); }
};

// ---------------------------------------------------------------- the text service
class TextService : public ITfTextInputProcessorEx, public ITfKeyEventSink, public ITfCompositionSink, public ITfActiveLanguageProfileNotifySink,
                    public ITfTextLayoutSink, public ITfDisplayAttributeProvider, public ITfThreadMgrEventSink {
    LONG ref = 1;
    ITfThreadMgr* tm = nullptr;
    TfClientId cid = TF_CLIENTID_NULL;
    ITfComposition* comp = nullptr;
    std::string buf;
    std::vector<Cand> cands;
    size_t page = 0;
    size_t sel = 0;  // highlighted candidate within the current page
    DWORD profCookie = TF_INVALID_COOKIE;
    DWORD focusCookie = TF_INVALID_COOKIE;
    ITfContext* layoutCtx = nullptr;  // context whose layout changes move the window while composing
    DWORD layoutCookie = TF_INVALID_COOKIE;
    ITfContext* uiCtx = nullptr;  // context a mouse click in the window commits into
    TfGuidAtom attrAtom = TF_INVALID_GUIDATOM;
    ModeButton* button = nullptr;
    std::vector<std::wstring> assoc;  // continuations on screen; empty = not offering any
    std::wstring assocFrom;           // committed text they continue
    bool assocOn = true;
    bool assocOwn = false;  // this host may not write the registry, so its own choice stands
    bool chinese = true;
    int mode = 0;  // 0 pinyin, 1 wubi86, 2 wubi98
    bool modeOwn = false;
    bool wubi = false;
    static const wchar_t* ModeName(int m) { return m == 2 ? L"五笔98" : m == 1 ? L"五笔86" : L"拼音"; }
    bool shiftAlone = false;
    RECT anchor = {0, 0, 0, 0};
    bool hasAnchor = false;
    RECT commitRc = {0, 0, 0, 0};
    bool hasCommitRc = false;
    CandWnd wnd;
    static const size_t kPage = 9;

public:
    TextService() { InterlockedIncrement(&g_dllRef); }
    ~TextService() { InterlockedDecrement(&g_dllRef); }

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID r, void** pp) override {
        if (r == IID_IUnknown || r == IID_ITfTextInputProcessor) *pp = static_cast<ITfTextInputProcessor*>(this);
        else if (r == IID_ITfTextInputProcessorEx) *pp = static_cast<ITfTextInputProcessorEx*>(this);
        else if (r == IID_ITfKeyEventSink) *pp = static_cast<ITfKeyEventSink*>(this);
        else if (r == IID_ITfCompositionSink) *pp = static_cast<ITfCompositionSink*>(this);
        else if (r == IID_ITfActiveLanguageProfileNotifySink) *pp = static_cast<ITfActiveLanguageProfileNotifySink*>(this);
        else if (r == IID_ITfTextLayoutSink) *pp = static_cast<ITfTextLayoutSink*>(this);
        else if (r == IID_ITfDisplayAttributeProvider) *pp = static_cast<ITfDisplayAttributeProvider*>(this);
        else if (r == IID_ITfThreadMgrEventSink) *pp = static_cast<ITfThreadMgrEventSink*>(this);
        else { *pp = nullptr; return E_NOINTERFACE; }
        AddRef(); return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&ref); }
    STDMETHODIMP_(ULONG) Release() override { LONG r = InterlockedDecrement(&ref); if (!r) delete this; return r; }

    // ITfTextInputProcessor(Ex)
    STDMETHODIMP Activate(ITfThreadMgr* t, TfClientId id) override { return ActivateEx(t, id, 0); }
    STDMETHODIMP ActivateEx(ITfThreadMgr* t, TfClientId id, DWORD) override {
        tm = t; tm->AddRef(); cid = id;
        SyncMode();
        {
            ITfSource* src = nullptr;
            if (SUCCEEDED(tm->QueryInterface(IID_ITfSource, (void**)&src))) {
                src->AdviseSink(IID_ITfActiveLanguageProfileNotifySink, static_cast<ITfActiveLanguageProfileNotifySink*>(this), &profCookie);
                src->AdviseSink(IID_ITfThreadMgrEventSink, static_cast<ITfThreadMgrEventSink*>(this), &focusCookie);
                src->Release();
            }
            ITfCategoryMgr* cm = nullptr;
            if (SUCCEEDED(CoCreateInstance(CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER, IID_ITfCategoryMgr, (void**)&cm))) {
                cm->RegisterGUID(GUID_DispAttrInput, &attrAtom);
                cm->Release();
            }
        }
        ITfKeystrokeMgr* km = nullptr;
        if (SUCCEEDED(tm->QueryInterface(IID_ITfKeystrokeMgr, (void**)&km))) {
            HRESULT hAdv = km->AdviseKeyEventSink(cid, static_cast<ITfKeyEventSink*>(this), TRUE);
            DLOG("ActivateEx advise hr=0x%08lx cid=%ld", (long)hAdv, (long)cid);
            TF_PRESERVEDKEY k1 = {VK_OEM_3, TF_MOD_CONTROL | TF_MOD_SHIFT};  // Ctrl+~
            TF_PRESERVEDKEY k2 = {VK_OEM_3, TF_MOD_CONTROL};                  // Ctrl+`
            km->PreserveKey(cid, GUID_PK_Cycle, &k1, L"QCOM", 4);
            km->PreserveKey(cid, GUID_PK_Cycle2, &k2, L"QCOM", 4);
            km->Release();
        }
        wnd.onPick = [this](int i) { Click(i); };
        wnd.onPage = [this](int d) { if (uiCtx && Composing()) { ITfContext* c = uiCtx; c->AddRef(); TurnPage(c, d); c->Release(); } };
        wnd.onExpire = [this] { assoc.clear(); };
        AddButton();
        return S_OK;
    }
    STDMETHODIMP Deactivate() override {
        if (tm) {
            ITfSource* src = nullptr;
            if (SUCCEEDED(tm->QueryInterface(IID_ITfSource, (void**)&src))) {
                if (profCookie != TF_INVALID_COOKIE) src->UnadviseSink(profCookie);
                if (focusCookie != TF_INVALID_COOKIE) src->UnadviseSink(focusCookie);
                src->Release();
            }
            profCookie = focusCookie = TF_INVALID_COOKIE;
        }
        if (tm) {
            ITfKeystrokeMgr* km = nullptr;
            if (SUCCEEDED(tm->QueryInterface(IID_ITfKeystrokeMgr, (void**)&km))) {
                TF_PRESERVEDKEY k1 = {VK_OEM_3, TF_MOD_CONTROL | TF_MOD_SHIFT}, k2 = {VK_OEM_3, TF_MOD_CONTROL};
                km->UnpreserveKey(GUID_PK_Cycle, &k1);
                km->UnpreserveKey(GUID_PK_Cycle2, &k2);
                km->UnadviseKeyEventSink(cid); km->Release();
            }
        }
        RemoveButton();
        WatchLayout(nullptr);
        wnd.Destroy();
        SetUiContext(nullptr);
        if (comp) { comp->Release(); comp = nullptr; }
        buf.clear(); cands.clear(); assoc.clear();
        if (tm) { tm->Release(); tm = nullptr; }
        cid = TF_CLIENTID_NULL;
        return S_OK;
    }

    // ITfActiveLanguageProfileNotifySink: re-sync when QCOM-IME becomes active
    STDMETHODIMP OnActivated(REFCLSID clsid, REFGUID profile, BOOL activated) override {
        if (activated && clsid == CLSID_QCOM_IME) {
            modeOwn = false;
            SyncMode();
            SetMode(uiCtx, mode, false);  // ends any unfinished composition
        }
        return S_OK;
    }

    // ITfThreadMgrEventSink: suggestions belong to the field they were offered in.
    STDMETHODIMP OnInitDocumentMgr(ITfDocumentMgr*) override { return S_OK; }
    STDMETHODIMP OnUninitDocumentMgr(ITfDocumentMgr*) override { return S_OK; }
    STDMETHODIMP OnSetFocus(ITfDocumentMgr* focus, ITfDocumentMgr* previous) override { if (focus != previous) EndAssoc(); return S_OK; }
    STDMETHODIMP OnPushContext(ITfContext*) override { return S_OK; }
    STDMETHODIMP OnPopContext(ITfContext*) override { return S_OK; }

    // ITfCompositionSink
    STDMETHODIMP OnCompositionTerminated(TfEditCookie ec, ITfComposition* ended) override {
        ITfRange* r = nullptr;
        ITfContext* c = nullptr;
        if (ended && SUCCEEDED(ended->GetRange(&r))) {  // the text stays in the document; drop its underline
            if (SUCCEEDED(r->GetContext(&c))) { Underline(ec, c, r, false); c->Release(); }
            r->Release();
        }
        if (comp) { comp->Release(); comp = nullptr; }
        WatchLayout(nullptr);
        buf.clear(); cands.clear(); wnd.Hide();
        return S_OK;
    }

    // ITfTextLayoutSink: the application scrolled, moved or reflowed; keep the window at the composition.
    STDMETHODIMP OnLayoutChange(ITfContext* c, TfLayoutCode code, ITfContextView*) override {
        if (code != TF_LC_CHANGE || !comp || !wnd.Visible()) return S_OK;
        AddRef();
        std::shared_ptr<TextService> self(this, [](TextService* p) { p->Release(); });
        EditSession* es = new EditSession([self, c](TfEditCookie ec) -> HRESULT {
            ITfRange* r = nullptr;
            RECT rc;
            if (!self->comp || FAILED(self->comp->GetRange(&r))) return S_OK;
            if (TextRect(ec, c, r, rc)) { self->anchor = rc; self->wnd.MoveTo(rc); }
            r->Release();
            return S_OK;
        });
        HRESULT hr;
        c->RequestEditSession(cid, es, TF_ES_ASYNCDONTCARE | TF_ES_READ, &hr);
        es->Release();
        return S_OK;
    }

    // ITfDisplayAttributeProvider
    STDMETHODIMP EnumDisplayAttributeInfo(IEnumTfDisplayAttributeInfo** pp) override { *pp = new DispAttrEnum(); return S_OK; }
    STDMETHODIMP GetDisplayAttributeInfo(REFGUID g, ITfDisplayAttributeInfo** pp) override {
        if (g != GUID_DispAttrInput) { *pp = nullptr; return E_INVALIDARG; }
        *pp = new DispAttrInfo();
        return S_OK;
    }

    // ITfKeyEventSink
    STDMETHODIMP OnSetFocus(BOOL fg) override { if (!fg) { assoc.clear(); wnd.Hide(); } return S_OK; }
    STDMETHODIMP OnTestKeyDown(ITfContext* c, WPARAM w, LPARAM l, BOOL* eaten) override {
        if (Track(w)) *eaten = FALSE;
        else { DismissAssoc(c, w); *eaten = Wants(w, l); }
        DLOG("OnTestKeyDown vk=0x%lx eaten=%ld", (long)w, (long)*eaten);
        return S_OK;
    }
    STDMETHODIMP OnKeyDown(ITfContext* c, WPARAM w, LPARAM l, BOOL* eaten) override {
        *eaten = FALSE;
        DLOG("OnKeyDown vk=0x%lx", (long)w);
        if (Track(w)) return S_OK;
        if (!Composing()) SyncMode();
        DismissAssoc(c, w);
        if (!Wants(w, l)) return S_OK;
        *eaten = TRUE;
        Handle(c, w, l);
        return S_OK;
    }
    STDMETHODIMP OnTestKeyUp(ITfContext*, WPARAM w, LPARAM, BOOL* eaten) override { *eaten = (w == VK_SHIFT && shiftAlone); return S_OK; }
    STDMETHODIMP OnKeyUp(ITfContext* c, WPARAM w, LPARAM, BOOL* eaten) override {
        *eaten = FALSE;
        if (w == VK_SHIFT && shiftAlone) {
            shiftAlone = false;
            ToggleLanguage(c);
            *eaten = TRUE;
        }
        return S_OK;
    }
    STDMETHODIMP OnPreservedKey(ITfContext* c, REFGUID g, BOOL* eaten) override {
        *eaten = FALSE;
        if (g == GUID_PK_Cycle || g == GUID_PK_Cycle2) {
            SyncMode();
            SetMode(c, NextInstalledMode(mode, InstalledModes()), true);
            Notify(c, ModeName(mode));
            *eaten = TRUE;
        }
        return S_OK;
    }

private:
    int SyncMode() {
        DWORD mask = InstalledModes();
        if (!modeOwn) {
            DWORD def = 0, sz = sizeof(def);
            if (RegGetValueW(HKEY_LOCAL_MACHINE, L"Software\\QCOM-IME", L"DefaultMode", RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY, nullptr, &def, &sz) != ERROR_SUCCESS) def = 0;
            int prev = mode;
            mode = NormalizeMode((int)UserSetting(L"Software\\QCOM-IME", L"Mode", def), mask);
            if (mode != prev && button) button->Update();
        } else {
            mode = NormalizeMode(mode, mask);
        }
        wubi = mode != 0;
        return mode;
    }
    // Returns true if this is the Shift key itself (never eaten); maintains "Shift pressed alone" state.
    bool Track(WPARAM w) {
        if (w == VK_SHIFT || w == VK_LSHIFT || w == VK_RSHIFT) {
            if (!(GetKeyState(VK_CONTROL) & 0x8000) && !(GetKeyState(VK_MENU) & 0x8000)) shiftAlone = true;
            return true;
        }
        shiftAlone = false;
        return false;
    }
    static bool Down(int vk) { return (GetKeyState(vk) & 0x8000) != 0; }
    bool Composing() const { return !buf.empty(); }

    bool IsAssocKey(WPARAM w) const {
        if (assoc.empty() || Down(VK_CONTROL) || Down(VK_MENU) || Down(VK_SHIFT)) return false;
        return w == VK_ESCAPE || (w >= '1' && w < '1' + assoc.size());
    }
    // Any key other than a selection made where they were offered closes the suggestions and then acts as usual.
    void DismissAssoc(ITfContext* c, WPARAM w) {
        if (!assoc.empty() && (c != uiCtx || !IsAssocKey(w) || !wnd.Visible())) EndAssoc();
    }
    void EndAssoc() {
        if (assoc.empty()) return;
        assoc.clear();
        if (!Composing()) wnd.Hide();
    }

    static wchar_t PunctOf(WPARAM vk, std::wstring& out) {
        bool sh = Down(VK_SHIFT);
        switch (vk) {
        case VK_OEM_COMMA: out = sh ? L"《" : L"，"; return 1;
        case VK_OEM_PERIOD: out = sh ? L"》" : L"。"; return 1;
        case VK_OEM_2: out = sh ? L"？" : L"、"; return 1;
        case VK_OEM_1: out = sh ? L"：" : L"；"; return 1;
        case VK_OEM_5: out = sh ? L"｜" : L"、"; return 1;
        case '1': if (sh) { out = L"！"; return 1; } break;
        case '4': if (sh) { out = L"￥"; return 1; } break;
        case '6': if (sh) { out = L"……"; return 1; } break;
        case '9': if (sh) { out = L"（"; return 1; } break;
        case '0': if (sh) { out = L"）"; return 1; } break;
        case VK_OEM_MINUS: if (sh) { out = L"——"; return 1; } break;
        }
        return 0;
    }

    bool Wants(WPARAM w, LPARAM) {
        if (!chinese) return false;
        if (Down(VK_CONTROL) || Down(VK_MENU)) return false;
        if (IsAssocKey(w)) return true;
        bool sh = Down(VK_SHIFT);
        if (w >= 'A' && w <= 'Z') return !sh;
        std::wstring p;
        if (Composing()) {
            if (w == VK_SPACE || w == VK_RETURN || w == VK_ESCAPE || w == VK_BACK || w == VK_PRIOR || w == VK_NEXT || w == VK_LEFT || w == VK_RIGHT) return true;
            if (!sh && (w >= '1' && w <= '9')) return true;
            if (!sh && (w == VK_OEM_MINUS || w == VK_OEM_PLUS)) return true;
        }
        return PunctOf(w, p) != 0;
    }

    void Handle(ITfContext* c, WPARAM w, LPARAM) {
        if (IsAssocKey(w)) {
            if (w == VK_ESCAPE) EndAssoc();
            else PickAssoc(c, w - '1');
            return;
        }
        if (w >= 'A' && w <= 'Z') {
            if (wubi && buf.size() >= 4) {  // 5th key: push out the first candidate
                if (cands.empty()) CancelComposition(c);
                else { Cand cd = cands[0]; CommitText(c, cd.text); buf.clear(); cands.clear(); wnd.Hide(); }
            }
            buf.push_back((char)(w - 'A' + 'a'));
            if (wubi) {
                Query(buf, cands, mode);
                if (buf.size() == 4 && cands.size() == 1) {  // unique 4-code: commit immediately
                    page = 0; sel = 0; Select(c, 0); return;
                }
            }
            Refresh(c);
            return;
        }
        if (Composing()) {
            if (w == VK_SPACE) { Select(c, (int)sel); return; }
            if (w == VK_RETURN) { CommitText(c, std::wstring(buf.begin(), buf.end())); buf.clear(); cands.clear(); wnd.Hide(); return; }
            if (w == VK_ESCAPE) { CancelComposition(c); return; }
            if (w == VK_BACK) { buf.pop_back(); if (buf.empty()) CancelComposition(c); else Refresh(c); return; }
            if (w == VK_NEXT || w == VK_OEM_PLUS) { TurnPage(c, 1); return; }
            if (w == VK_PRIOR || w == VK_OEM_MINUS) { TurnPage(c, -1); return; }
            if (w == VK_RIGHT) {
                if (page * kPage + sel + 1 < cands.size()) { if (++sel >= kPage) { page++; sel = 0; } }
                Refresh(c, false); return;
            }
            if (w == VK_LEFT) {
                if (sel) sel--; else if (page) { page--; sel = kPage - 1; }
                Refresh(c, false); return;
            }
            if (w >= '1' && w <= '9') { Select(c, (int)(w - '1')); return; }
        }
        std::wstring p;
        if (PunctOf(w, p)) {
            std::wstring pre;
            if (Composing()) {
                pre = page * kPage + sel < cands.size() ? cands[page * kPage + sel].text : std::wstring(buf.begin(), buf.end());
                buf.clear(); cands.clear(); wnd.Hide();
            }
            CommitText(c, pre + p);
        }
    }

    void TurnPage(ITfContext* c, int delta) {
        if (delta > 0 && (page + 1) * kPage < cands.size()) { page++; sel = 0; }
        else if (delta < 0 && page) { page--; sel = 0; }
        Refresh(c, false);
    }

    void Select(ITfContext* c, int idx) {
        size_t i = page * kPage + idx;
        if (i >= cands.size() && wubi) { if (idx == 0) CancelComposition(c); return; }
        if (i >= cands.size()) { if (idx == 0 && cands.empty()) { CommitText(c, std::wstring(buf.begin(), buf.end())); buf.clear(); wnd.Hide(); } return; }
        Cand cd = cands[i];
        buf.erase(0, std::min((size_t)cd.len, buf.size()));
        CommitText(c, cd.text);
        if (buf.empty()) { cands.clear(); wnd.Hide(); ShowAssoc(c, cd.text); }
        else Refresh(c);
    }

    // ---- association
    // Shared with other programs through the registry.
    bool AssocOn() {
        if (!assocOwn) assocOn = UserSetting(L"Software\\QCOM-IME", L"Assoc", 1) != 0;
        return assocOn;
    }
    void ShowAssoc(ITfContext* c, const std::wstring& committed, bool chained = false) {
        if (!AssocOn()) return;
        assoc = Associate(committed);
        if (assoc.empty()) return;
        assocFrom = committed;
        SetUiContext(c);
        RECT at = hasCommitRc ? RECT{commitRc.right, commitRc.top, commitRc.right, commitRc.bottom} : CaretAnchor(c);
        UiModel m;
        m.items = assoc;
        m.compact = true;
        wnd.Show(m, at, 5000, chained);
    }
    void PickAssoc(ITfContext* c, size_t i) {
        if (i >= assoc.size()) return;
        std::wstring word = assoc[i], context = assocFrom + word;
        assoc.clear(); wnd.Hide();
        CommitText(c, word);
        ShowAssoc(c, context, true);
    }

    // ---- mouse, language and mode
    void Click(int i) {
        if (!uiCtx) return;
        ITfContext* c = uiCtx;
        c->AddRef();
        if (!assoc.empty()) PickAssoc(c, i);
        else if (Composing()) Select(c, i);
        c->Release();
    }
    void SetUiContext(ITfContext* c) {
        if (c) c->AddRef();
        if (uiCtx) uiCtx->Release();
        uiCtx = c;
    }
    void ToggleLanguage(ITfContext* c) {
        if (Composing()) { if (c) CancelComposition(c); else { buf.clear(); cands.clear(); wnd.Hide(); } }
        EndAssoc();
        chinese = !chinese;
        if (button) button->Update();
    }
    void SetMode(ITfContext* c, int m, bool persist = true) {
        if (Composing()) { if (c) CancelComposition(c); else { buf.clear(); cands.clear(); wnd.Hide(); } }
        EndAssoc();
        mode = NormalizeMode(m, InstalledModes());
        wubi = mode != 0;
        chinese = true;
        if (persist) {
            DWORD v = (DWORD)mode;
            modeOwn = RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\QCOM-IME", L"Mode", REG_DWORD, &v, sizeof(v)) != ERROR_SUCCESS;
        }
        if (button) button->Update();
    }
    ITfContext* FocusContext() const {  // AddRef'd; may be null
        ITfDocumentMgr* dm = nullptr;
        ITfContext* c = nullptr;
        if (tm && SUCCEEDED(tm->GetFocus(&dm)) && dm) { dm->GetTop(&c); dm->Release(); }
        return c;
    }
    // Owner for the popup menu. Clicking the taskbar can leave this thread without a focus window.
    HWND MenuOwner() const {
        HWND h = nullptr;
        if (ITfContext* c = FocusContext()) {
            ITfContextView* v = nullptr;
            if (SUCCEEDED(c->GetActiveView(&v)) && v) { v->GetWnd(&h); v->Release(); }
            c->Release();
        }
        return h ? h : GetFocus();
    }
    void Command(UINT id) {
        ITfContext* c = FocusContext();
        if (id == kCmdLang) ToggleLanguage(c);
        else if (id >= kCmdPinyin && id <= kCmdWubi98) SetMode(c, (int)(id - kCmdPinyin), true);
        else if (id == kCmdAssoc) {
            assocOn = !AssocOn();
            EndAssoc();
            DWORD v = assocOn;
            assocOwn = RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\QCOM-IME", L"Assoc", REG_DWORD, &v, sizeof(v)) != ERROR_SUCCESS;
        }
        if (c) c->Release();
    }
    void AddButton() {
        ITfLangBarItemMgr* mgr = nullptr;
        if (FAILED(tm->QueryInterface(IID_ITfLangBarItemMgr, (void**)&mgr)) &&
            FAILED(CoCreateInstance(CLSID_TF_LangBarItemMgr, nullptr, CLSCTX_INPROC_SERVER, IID_ITfLangBarItemMgr, (void**)&mgr))) return;
        button = new ModeButton();
        button->state = [this] { return ModeState{chinese, SyncMode(), AssocOn(), InstalledModes()}; };
        button->command = [this](UINT id) { Command(id); };
        button->menuOwner = [this] { return MenuOwner(); };
        HRESULT hr = mgr->AddItem(button);
        DLOG("AddItem hr=0x%08lx", (long)hr);
        if (FAILED(hr)) { button->Detach(); button->Release(); button = nullptr; }
        mgr->Release();
    }
    void RemoveButton() {
        if (!button) return;
        ITfLangBarItemMgr* mgr = nullptr;
        if (SUCCEEDED(tm->QueryInterface(IID_ITfLangBarItemMgr, (void**)&mgr)) ||
            SUCCEEDED(CoCreateInstance(CLSID_TF_LangBarItemMgr, nullptr, CLSCTX_INPROC_SERVER, IID_ITfLangBarItemMgr, (void**)&mgr))) {
            mgr->RemoveItem(button);
            mgr->Release();
        }
        button->Detach();
        button->Release();
        button = nullptr;
    }

    // ---- composition plumbing
    // allowAsync: only for sessions whose callback owns everything it uses.
    HRESULT Run(ITfContext* c, std::function<HRESULT(TfEditCookie)> f, bool allowAsync = false) {
        EditSession* es = new EditSession(std::move(f));
        HRESULT hr = E_FAIL, hr2;
        hr2 = c->RequestEditSession(cid, es, TF_ES_SYNC | TF_ES_READWRITE, &hr);
        if (allowAsync && (hr2 == TF_E_SYNCHRONOUS || hr == TF_E_SYNCHRONOUS))
            hr2 = c->RequestEditSession(cid, es, TF_ES_ASYNCDONTCARE | TF_ES_READWRITE, &hr);
        DLOG("RequestEditSession hr2=0x%08lx hr=0x%08lx ctx=%ld", (long)hr2, (long)hr, (long)(c != nullptr));
        es->Release();
        return FAILED(hr2) ? hr2 : hr;
    }

    HRESULT EnsureComposition(TfEditCookie ec, ITfContext* c) {
        if (comp) return S_OK;
        ITfInsertAtSelection* ias = nullptr;
        HRESULT hr = c->QueryInterface(IID_ITfInsertAtSelection, (void**)&ias);
        if (FAILED(hr)) return hr;
        ITfRange* r = nullptr;
        hr = ias->InsertTextAtSelection(ec, TF_IAS_QUERYONLY, nullptr, 0, &r);
        ias->Release();
        if (FAILED(hr)) return hr;
        ITfContextComposition* cc = nullptr;
        hr = c->QueryInterface(IID_ITfContextComposition, (void**)&cc);
        if (SUCCEEDED(hr)) {
            hr = cc->StartComposition(ec, r, static_cast<ITfCompositionSink*>(this), &comp);
            cc->Release();
        }
        r->Release();
        if (SUCCEEDED(hr) && comp) WatchLayout(c);
        return hr;
    }

    static void MoveCaretToEnd(TfEditCookie ec, ITfContext* c, ITfRange* r) {
        ITfRange* e = nullptr;
        if (SUCCEEDED(r->Clone(&e))) {
            e->Collapse(ec, TF_ANCHOR_END);
            TF_SELECTION sel = {e, {TF_AE_NONE, FALSE}};
            c->SetSelection(ec, 1, &sel);
            e->Release();
        }
    }

    static bool TextRect(TfEditCookie ec, ITfContext* c, ITfRange* r, RECT& rc) {
        ITfContextView* v = nullptr;
        if (FAILED(c->GetActiveView(&v))) return false;
        BOOL clipped;
        rc = {0, 0, 0, 0};
        // Some applications report success with an empty rectangle.
        bool ok = SUCCEEDED(v->GetTextExt(ec, r, &rc, &clipped)) && rc.bottom > rc.top && (rc.left || rc.top);
        v->Release();
        return ok;
    }
    RECT FallbackAnchor() const {
        GUITHREADINFO gi = {sizeof(gi)};
        if (GetGUIThreadInfo(0, &gi) && gi.hwndCaret) {
            POINT p1 = {gi.rcCaret.left, gi.rcCaret.top}, p2 = {gi.rcCaret.right, gi.rcCaret.bottom};
            ClientToScreen(gi.hwndCaret, &p1); ClientToScreen(gi.hwndCaret, &p2);
            return {p1.x, p1.y, p2.x, p2.y};
        }
        if (hasAnchor) return anchor;  // same composition: better than jumping to the mouse pointer
        POINT p; GetCursorPos(&p);
        return {p.x, p.y, p.x, p.y + 20};
    }
    // Where the insertion point is, according to the text store; popups without a composition go there.
    RECT CaretAnchor(ITfContext* c) {
        RECT rc = {0, 0, 0, 0};
        bool got = false;
        if (c) Run(c, [&](TfEditCookie ec) -> HRESULT {
            TF_SELECTION picked = {};
            ULONG n = 0;
            if (SUCCEEDED(c->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &picked, &n)) && n) {
                got = TextRect(ec, c, picked.range, rc);
                picked.range->Release();
            }
            return S_OK;
        });
        return got ? rc : FallbackAnchor();
    }
    void WatchLayout(ITfContext* c) {
        if (!c) hasAnchor = false;  // the composition is over
        if (c == layoutCtx) return;
        if (layoutCtx) {
            ITfSource* src = nullptr;
            if (SUCCEEDED(layoutCtx->QueryInterface(IID_ITfSource, (void**)&src))) { src->UnadviseSink(layoutCookie); src->Release(); }
            layoutCtx->Release();
            layoutCtx = nullptr;
        }
        if (!c) return;
        ITfSource* src = nullptr;
        if (FAILED(c->QueryInterface(IID_ITfSource, (void**)&src))) return;
        if (SUCCEEDED(src->AdviseSink(IID_ITfTextLayoutSink, static_cast<ITfTextLayoutSink*>(this), &layoutCookie))) {
            layoutCtx = c;
            c->AddRef();
        }
        src->Release();
    }
    void Underline(TfEditCookie ec, ITfContext* c, ITfRange* r, bool on) {
        ITfProperty* prop = nullptr;
        if (FAILED(c->GetProperty(GUID_PROP_ATTRIBUTE, &prop))) return;
        if (on) {
            VARIANT v;
            v.vt = VT_I4;
            v.lVal = (LONG)attrAtom;
            prop->SetValue(ec, r, &v);
        } else prop->Clear(ec, r);
        prop->Release();
    }

    void Refresh(ITfContext* c, bool requery = true) {
        if (requery) { Query(buf, cands, mode); page = 0; sel = 0; }
        std::wstring wb(buf.begin(), buf.end());
        RECT rc = {0, 0, 0, 0};
        bool gotRc = false;
        Run(c, [&](TfEditCookie ec) -> HRESULT {
            HRESULT hr = EnsureComposition(ec, c);
            if (FAILED(hr) || !comp) return hr;
            ITfRange* r = nullptr;
            if (FAILED(comp->GetRange(&r))) return E_FAIL;
            r->SetText(ec, 0, wb.c_str(), (LONG)wb.size());
            Underline(ec, c, r, true);
            MoveCaretToEnd(ec, c, r);
            gotRc = TextRect(ec, c, r, rc);
            r->Release();
            return S_OK;
        });
        anchor = gotRc ? rc : FallbackAnchor();
        hasAnchor = true;
        SetUiContext(c);
        UiModel m;
        m.header = wubi ? wb : Segment(buf);
        m.tag = ModeName(mode);
        for (size_t i = page * kPage; i < cands.size() && i < (page + 1) * kPage; i++) m.items.push_back(cands[i].text);
        m.sel = m.items.empty() ? -1 : (int)sel;
        m.paged = cands.size() > kPage;
        m.prev = page > 0;
        m.next = (page + 1) * kPage < cands.size();
        wnd.Show(m, anchor);
    }

    void Notify(ITfContext* c, const wchar_t* text) {
        UiModel m;
        m.badge = mode ? L"五" : L"拼";
        m.items = {text};
        m.numbered = false;
        m.toast = true;
        wnd.Show(m, CaretAnchor(c), 900);
    }

    void CommitText(ITfContext* c, const std::wstring& text) {
        hasCommitRc = false;
        AddRef();
        std::shared_ptr<TextService> self(this, [](TextService* p) { p->Release(); });
        Run(c, [this, self, c, text](TfEditCookie ec) -> HRESULT {
            HRESULT hr = EnsureComposition(ec, c);
            if (FAILED(hr) || !comp) return hr;
            ITfRange* r = nullptr;
            if (SUCCEEDED(comp->GetRange(&r))) {
                r->SetText(ec, 0, text.c_str(), (LONG)text.size());
                Underline(ec, c, r, false);
                MoveCaretToEnd(ec, c, r);
                hasCommitRc = TextRect(ec, c, r, commitRc);
                r->Release();
            }
            comp->EndComposition(ec);
            comp->Release(); comp = nullptr;
            WatchLayout(nullptr);
            return S_OK;
        }, true);
    }

    void CancelComposition(ITfContext* c) {
        buf.clear(); cands.clear(); wnd.Hide();
        if (!comp) return;
        Run(c, [&](TfEditCookie ec) -> HRESULT {
            ITfRange* r = nullptr;
            if (comp && SUCCEEDED(comp->GetRange(&r))) { r->SetText(ec, 0, L"", 0); r->Release(); }
            if (comp) { comp->EndComposition(ec); comp->Release(); comp = nullptr; }
            WatchLayout(nullptr);
            return S_OK;
        });
    }
};

// ---------------------------------------------------------------- class factory / registration
class Factory : public IClassFactory {
    LONG ref = 1;
public:
    STDMETHODIMP QueryInterface(REFIID r, void** pp) override {
        if (r == IID_IUnknown || r == IID_IClassFactory) { *pp = this; AddRef(); return S_OK; }
        *pp = nullptr; return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&ref); }
    STDMETHODIMP_(ULONG) Release() override { LONG r = InterlockedDecrement(&ref); if (!r) delete this; return r; }
    STDMETHODIMP CreateInstance(IUnknown* outer, REFIID r, void** pp) override {
        if (outer) return CLASS_E_NOAGGREGATION;
        TextService* s = new TextService();
        HRESULT hr = s->QueryInterface(r, pp);
        s->Release();
        return hr;
    }
    STDMETHODIMP LockServer(BOOL l) override { if (l) InterlockedIncrement(&g_dllRef); else InterlockedDecrement(&g_dllRef); return S_OK; }
};

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) { g_hInst = h; DisableThreadLibraryCalls(h); }
    return TRUE;
}

STDAPI DllGetClassObject(REFCLSID clsid, REFIID riid, void** pp) {
    if (clsid != CLSID_QCOM_IME) return CLASS_E_CLASSNOTAVAILABLE;
    Factory* f = new Factory();
    HRESULT hr = f->QueryInterface(riid, pp);
    f->Release();
    return hr;
}
STDAPI DllCanUnloadNow() { return g_dllRef == 0 ? S_OK : S_FALSE; }

static std::wstring ClsidStr() {
    wchar_t s[64]; StringFromGUID2(CLSID_QCOM_IME, s, 64); return s;
}

STDAPI DllRegisterServer() {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(g_hInst, path, MAX_PATH);
    std::wstring key = L"CLSID\\" + ClsidStr();
    HKEY k;
    if (RegCreateKeyExW(HKEY_CLASSES_ROOT, key.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS) return SELFREG_E_CLASS;
    RegSetValueExW(k, nullptr, 0, REG_SZ, (BYTE*)kDesc, (DWORD)((wcslen(kDesc) + 1) * 2));
    RegCloseKey(k);
    if (RegCreateKeyExW(HKEY_CLASSES_ROOT, (key + L"\\InprocServer32").c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS) return SELFREG_E_CLASS;
    RegSetValueExW(k, nullptr, 0, REG_SZ, (BYTE*)path, (DWORD)((wcslen(path) + 1) * 2));
    const wchar_t* tm = L"Both";
    RegSetValueExW(k, L"ThreadingModel", 0, REG_SZ, (BYTE*)tm, (DWORD)((wcslen(tm) + 1) * 2));
    RegCloseKey(k);

    CoInitialize(nullptr);
    HRESULT hr = E_FAIL;
    ITfInputProcessorProfileMgr* pm = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER, IID_ITfInputProcessorProfileMgr, (void**)&pm))) {
        std::wstring icon = path;
        PathRemoveFileSpecW(&icon[0]); PathRemoveFileSpecW(&icon[0]);
        icon.resize(wcslen(icon.c_str()));
        icon += L"\\setup.exe";  // installed layout: <root>\<arch>\QCOM-IME.dll, <root>\setup.exe carries the icon
        const wchar_t* iconFile = GetFileAttributesW(icon.c_str()) != INVALID_FILE_ATTRIBUTES ? icon.c_str() : path;
        ULONG iconLen = (ULONG)wcslen(iconFile);
        hr = pm->RegisterProfile(CLSID_QCOM_IME, kLang, GUID_QCOM_IMEProfile, kDesc, (ULONG)wcslen(kDesc), iconFile, iconLen, 0, nullptr, 0, TRUE, 0);
        pm->Release();
    }
    if (SUCCEEDED(hr)) {
        ITfCategoryMgr* cm = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER, IID_ITfCategoryMgr, (void**)&cm))) {
            const GUID* cats[] = {&GUID_TFCAT_TIP_KEYBOARD, &GUID_TFCAT_TIPCAP_IMMERSIVESUPPORT, &GUID_TFCAT_TIPCAP_SYSTRAYSUPPORT,
                                  &GUID_TFCAT_TIPCAP_UIELEMENTENABLED, &GUID_TFCAT_TIPCAP_SECUREMODE, &GUID_TFCAT_TIPCAP_COMLESS,
                                  &GUID_TFCAT_DISPLAYATTRIBUTEPROVIDER};
            for (auto c : cats) cm->RegisterCategory(CLSID_QCOM_IME, *c, CLSID_QCOM_IME);
            cm->Release();
        }
    }
    CoUninitialize();
    return SUCCEEDED(hr) ? S_OK : hr;
}

STDAPI DllUnregisterServer() {
    CoInitialize(nullptr);
    ITfInputProcessorProfileMgr* pm = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER, IID_ITfInputProcessorProfileMgr, (void**)&pm))) {
        pm->UnregisterProfile(CLSID_QCOM_IME, kLang, GUID_QCOM_IMEProfile, 0);
        pm->Release();
    }
    ITfCategoryMgr* cm = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER, IID_ITfCategoryMgr, (void**)&cm))) {
        const GUID* cats[] = {&GUID_TFCAT_TIP_KEYBOARD, &GUID_TFCAT_TIPCAP_IMMERSIVESUPPORT, &GUID_TFCAT_TIPCAP_SYSTRAYSUPPORT,
                              &GUID_TFCAT_TIPCAP_UIELEMENTENABLED, &GUID_TFCAT_TIPCAP_SECUREMODE, &GUID_TFCAT_TIPCAP_COMLESS,
                                  &GUID_TFCAT_DISPLAYATTRIBUTEPROVIDER};
        for (auto c : cats) cm->UnregisterCategory(CLSID_QCOM_IME, *c, CLSID_QCOM_IME);
        cm->Release();
    }
    CoUninitialize();
    SHDeleteKeyW(HKEY_CLASSES_ROOT, (L"CLSID\\" + ClsidStr()).c_str());
    return S_OK;
}



