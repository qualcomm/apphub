// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause

// UI and behaviour test: compiles qcom-ime.cpp into the test and drives the text service against its own
// TSF text store, so typing, underline, caret following, suggestions, mouse and tray button are observable.
// Runs on a desktop session (it shows windows for a few seconds).  ui_test.exe [folder for screenshots]
#include "repo_data.h"
#include <textstor.h>
#include <stdio.h>

static int g_fail = 0, g_pass = 0;
static void Check(bool ok, const char* what) {
    ok ? g_pass++ : g_fail++;
    if (!ok) printf("FAIL %s\n", what);
}
static void Pump(int ms) {
    ULONGLONG end = GetTickCount64() + ms;
    MSG m;
    do {
        while (PeekMessage(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessage(&m); }
        Sleep(5);
    } while (GetTickCount64() < end);
}

// A one-line document. Character i is reported at (origin.x + 14 * i, origin.y), 24 px high.
class Store : public ITextStoreACP {
public:
    std::wstring text;
    LONG selStart = 0, selEnd = 0;
    POINT origin = {0, 0};
    HWND hwnd = nullptr;
    ITextStoreACPSink* sink = nullptr;
    DWORD lock = 0, queued = 0;

    void Type(wchar_t c) {  // what the application does with a key the IME did not take
        text.replace(selStart, selEnd - selStart, 1, c);
        selStart = selEnd = selStart + 1;
        if (sink) {
            TS_TEXTCHANGE ch = {selStart - 1, selStart - 1, selStart};
            sink->OnTextChange(0, &ch);
            sink->OnSelectionChange();
        }
    }
    void Clear() {
        LONG old = (LONG)text.size();
        text.clear(); selStart = selEnd = 0;
        if (sink) { TS_TEXTCHANGE ch = {0, old, 0}; sink->OnTextChange(0, &ch); sink->OnSelectionChange(); }
    }
    void Scroll(int dx, int dy) {
        origin.x += dx; origin.y += dy;
        if (sink) sink->OnLayoutChange(TS_LC_CHANGE, 1);
    }

    STDMETHODIMP QueryInterface(REFIID r, void** pp) override {
        if (r == IID_IUnknown || r == IID_ITextStoreACP) { *pp = this; return S_OK; }
        *pp = nullptr; return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return 2; }  // lives on the stack of main()
    STDMETHODIMP_(ULONG) Release() override { return 1; }
    STDMETHODIMP AdviseSink(REFIID, IUnknown* p, DWORD) override {
        if (sink) sink->Release();
        return p->QueryInterface(IID_ITextStoreACPSink, (void**)&sink);
    }
    STDMETHODIMP UnadviseSink(IUnknown*) override { if (sink) { sink->Release(); sink = nullptr; } return S_OK; }
    STDMETHODIMP RequestLock(DWORD flags, HRESULT* hr) override {
        if (!sink) return E_UNEXPECTED;
        if (lock) {
            if (flags & TS_LF_SYNC) { *hr = TS_E_SYNCHRONOUS; return S_OK; }
            queued = flags; *hr = TS_S_ASYNC; return S_OK;
        }
        lock = flags;
        *hr = sink->OnLockGranted(flags);
        while (queued) { DWORD f = queued; queued = 0; lock = f; sink->OnLockGranted(f); }
        lock = 0;
        return S_OK;
    }
    STDMETHODIMP GetStatus(TS_STATUS* s) override { s->dwDynamicFlags = 0; s->dwStaticFlags = TS_SS_NOHIDDENTEXT; return S_OK; }
    STDMETHODIMP QueryInsert(LONG s, LONG e, ULONG, LONG* rs, LONG* re) override { *rs = s; *re = e; return S_OK; }
    STDMETHODIMP GetSelection(ULONG index, ULONG count, TS_SELECTION_ACP* sel, ULONG* fetched) override {
        *fetched = 0;
        if (!count || (index != 0 && index != TS_DEFAULT_SELECTION)) return S_OK;
        sel[0] = {selStart, selEnd, {TS_AE_END, FALSE}};
        *fetched = 1;
        return S_OK;
    }
    STDMETHODIMP SetSelection(ULONG count, const TS_SELECTION_ACP* sel) override {
        if (count) { selStart = sel[0].acpStart; selEnd = sel[0].acpEnd; }
        return S_OK;
    }
    STDMETHODIMP GetText(LONG s, LONG e, WCHAR* plain, ULONG cch, ULONG* got, TS_RUNINFO* runs, ULONG nRuns, ULONG* gotRuns, LONG* next) override {
        if (e < 0) e = (LONG)text.size();
        ULONG n = (ULONG)(e - s);
        if (cch) n = std::min(n, cch);
        if (cch) memcpy(plain, text.data() + s, n * sizeof(wchar_t));
        *got = cch ? n : 0;
        if (nRuns) { runs[0] = {n, TS_RT_PLAIN}; *gotRuns = 1; } else *gotRuns = 0;
        *next = s + n;
        return S_OK;
    }
    STDMETHODIMP SetText(DWORD, LONG s, LONG e, const WCHAR* t, ULONG n, TS_TEXTCHANGE* ch) override {
        text.replace(s, e - s, t ? t : L"", n);
        *ch = {s, e, s + (LONG)n};
        selStart = selEnd = s + n;
        return S_OK;
    }
    STDMETHODIMP InsertTextAtSelection(DWORD flags, const WCHAR* t, ULONG n, LONG* s, LONG* e, TS_TEXTCHANGE* ch) override {
        LONG a = selStart, b = selEnd;
        if (flags & TS_IAS_QUERYONLY) { *s = a; *e = b; return S_OK; }
        text.replace(a, b - a, t ? t : L"", n);
        selStart = selEnd = a + n;
        if (s) *s = a;
        if (e) *e = a + n;
        *ch = {a, b, a + (LONG)n};
        return S_OK;
    }
    STDMETHODIMP GetFormattedText(LONG, LONG, IDataObject**) override { return E_NOTIMPL; }
    STDMETHODIMP GetEmbedded(LONG, REFGUID, REFIID, IUnknown**) override { return E_NOTIMPL; }
    STDMETHODIMP QueryInsertEmbedded(const GUID*, const FORMATETC*, BOOL* ok) override { *ok = FALSE; return S_OK; }
    STDMETHODIMP InsertEmbedded(DWORD, LONG, LONG, IDataObject*, TS_TEXTCHANGE*) override { return E_NOTIMPL; }
    STDMETHODIMP InsertEmbeddedAtSelection(DWORD, IDataObject*, LONG*, LONG*, TS_TEXTCHANGE*) override { return E_NOTIMPL; }
    STDMETHODIMP RequestSupportedAttrs(DWORD, ULONG, const TS_ATTRID*) override { return S_OK; }
    STDMETHODIMP RequestAttrsAtPosition(LONG, ULONG, const TS_ATTRID*, DWORD) override { return S_OK; }
    STDMETHODIMP RequestAttrsTransitioningAtPosition(LONG, ULONG, const TS_ATTRID*, DWORD) override { return S_OK; }
    STDMETHODIMP FindNextAttrTransition(LONG, LONG, ULONG, const TS_ATTRID*, DWORD, LONG* next, BOOL* found, LONG* off) override {
        *next = 0; *found = FALSE; *off = 0; return S_OK;
    }
    STDMETHODIMP RetrieveRequestedAttrs(ULONG, TS_ATTRVAL*, ULONG* got) override { *got = 0; return S_OK; }
    STDMETHODIMP GetEndACP(LONG* e) override { *e = (LONG)text.size(); return S_OK; }
    STDMETHODIMP GetActiveView(TsViewCookie* v) override { *v = 1; return S_OK; }
    STDMETHODIMP GetACPFromPoint(TsViewCookie, const POINT*, DWORD, LONG*) override { return E_NOTIMPL; }
    STDMETHODIMP GetTextExt(TsViewCookie, LONG s, LONG e, RECT* rc, BOOL* clipped) override {
        *rc = {origin.x + 14 * s, origin.y, origin.x + 14 * std::max(e, s), origin.y + 24};
        *clipped = FALSE;
        return S_OK;
    }
    STDMETHODIMP GetScreenExt(TsViewCookie, RECT* rc) override { return GetWindowRect(hwnd, rc) ? S_OK : E_FAIL; }
    STDMETHODIMP GetWnd(TsViewCookie, HWND* h) override { *h = hwnd; return S_OK; }
};

struct App {
    Store store;
    ITfThreadMgr* tm = nullptr;
    ITfDocumentMgr* dm = nullptr;
    ITfContext* ctx = nullptr;
    TfClientId cid = 0;
    TextService* ime = nullptr;

    // letters, digits, space, '\r'; < > arrows, ^ Esc, ~ Backspace, + PageDown, _ PageUp, ! a lone Shift, . full stop
    void Keys(const char* keys) {
        for (const char* k = keys; *k; k++) {
            WPARAM vk = (unsigned char)*k;
            switch (*k) {
            case '!': vk = VK_SHIFT; break;
            case '<': vk = VK_LEFT; break;
            case '>': vk = VK_RIGHT; break;
            case '^': vk = VK_ESCAPE; break;
            case '~': vk = VK_BACK; break;
            case '+': vk = VK_NEXT; break;
            case '_': vk = VK_PRIOR; break;
            case '.': vk = VK_OEM_PERIOD; break;
            default: if (*k >= 'a' && *k <= 'z') vk = *k - 'a' + 'A';
            }
            BOOL eaten = FALSE, up = FALSE;
            ime->OnTestKeyDown(ctx, vk, 1, &eaten);
            ime->OnKeyDown(ctx, vk, 1, &eaten);
            ime->OnKeyUp(ctx, vk, 1, &up);
            if (!eaten && (isalnum((unsigned char)*k) || *k == ' ')) store.Type((wchar_t)*k);
            Pump(15);
        }
        Pump(60);
    }
    void Reset() { Keys("^"); store.Clear(); Pump(30); }

    // Does the text carry QCOM-IME's display attribute (the composition underline)?
    bool Underlined() {
        bool result = false;
        EditSession* es = new EditSession([&](TfEditCookie ec) -> HRESULT {
            ITfProperty* prop = nullptr;
            ITfRange* start = nullptr;
            if (SUCCEEDED(ctx->GetProperty(GUID_PROP_ATTRIBUTE, &prop)) && SUCCEEDED(ctx->GetStart(ec, &start))) {
                LONG moved = 0;
                start->ShiftEnd(ec, 1, &moved, nullptr);
                VARIANT v;
                VariantInit(&v);
                if (moved == 1 && prop->GetValue(ec, start, &v) == S_OK) result = v.vt == VT_I4 && v.lVal != 0;
                start->Release();
            }
            if (prop) prop->Release();
            return S_OK;
        });
        HRESULT hr;
        ctx->RequestEditSession(cid, es, TF_ES_SYNC | TF_ES_READ, &hr);
        es->Release();
        return result;
    }
};

static HWND Cand() {  // ours only: an installed QCOM-IME has windows of the same class in other programs
    HWND h = nullptr;
    DWORD pid = 0;
    while ((h = FindWindowExW(nullptr, h, kCandClass, nullptr)) != nullptr)
        if (GetWindowThreadProcessId(h, &pid), pid == GetCurrentProcessId()) break;
    return h;
}
static bool CandVisible() { return Cand() && IsWindowVisible(Cand()); }
static RECT CandRect() { RECT r = {}; if (Cand()) GetWindowRect(Cand(), &r); return r; }

static void Shot(const std::wstring& dir, const wchar_t* name) {
    if (dir.empty() || !CandVisible()) return;
    Pump(150);
    RECT rc = CandRect();
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    HDC screen = GetDC(nullptr), dc = CreateCompatibleDC(screen);
    BITMAPINFO bi = {};
    bi.bmiHeader = {sizeof(bi.bmiHeader), w, -h, 1, 32, BI_RGB};
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(dc, bmp);
    BitBlt(dc, 0, 0, w, h, screen, rc.left, rc.top, SRCCOPY | CAPTUREBLT);
    GdiFlush();
    BITMAPFILEHEADER fh = {0x4D42, (DWORD)(54 + w * h * 4), 0, 0, 54};
    FILE* f = nullptr;
    if (!_wfopen_s(&f, (dir + L"\\" + name + L".bmp").c_str(), L"wb")) {
        fwrite(&fh, sizeof(fh), 1, f); fwrite(&bi.bmiHeader, sizeof(bi.bmiHeader), 1, f); fwrite(bits, 4, (size_t)w * h, f);
        fclose(f);
    }
    SelectObject(dc, old); DeleteObject(bmp); DeleteDC(dc); ReleaseDC(nullptr, screen);
}

static std::wstring First(const std::string& code, int mode = 0) {
    std::vector<struct Cand> out;
    Query(code, out, mode);
    return out.empty() ? L"" : out[0].text;
}
static std::wstring Nth(const std::string& code, size_t n) {
    std::vector<struct Cand> out;
    Query(code, out, 0);
    return out.size() > n ? out[n].text : L"";
}

static void TestSegmentAndAssociate() {
    Check(Segment("nihao") == L"ni'hao", "segment nihao");
    Check(Segment("zhongguoren") == L"zhong'guo'ren", "segment zhongguoren");
    Check(Segment("nih") == L"ni'h", "segment unfinished syllable");
    auto a = Associate(L"中国");
    Check(!a.empty() && a.size() <= 9 && std::find(a.begin(), a.end(), L"人民") != a.end(), "associate 中国 -> 人民");
    Check(Associate(L"我爱中国") == a, "associate uses the longest known tail");
    Check(Associate(L"abc").empty(), "nothing follows latin text");
}

static void TestComposeAndCommit(App& app, const std::wstring& shots) {
    app.Reset();
    app.Keys("nihao");
    Check(app.store.text == L"nihao", "composition is inline");
    Check(app.Underlined(), "composition is underlined");
    Check(CandVisible(), "candidate window shown");
    Shot(shots, L"pinyin");
    app.Keys(" ");
    Check(app.store.text == First("nihao"), "space commits the first candidate");
    Check(!app.Underlined(), "committed text is not underlined");
    app.Reset();
    app.Keys("shi>");
    Shot(shots, L"arrow");
    app.Keys(" ");
    Check(app.store.text == Nth("shi", 1), "right arrow selects the second candidate");
    app.Reset();
    app.Keys("shi+");
    Shot(shots, L"page2");
    app.Keys("1");
    Check(app.store.text == Nth("shi", 9), "page down then 1 commits the tenth");
    app.Reset();
    app.Keys("ni^");
    Check(app.store.text.empty() && !CandVisible(), "escape cancels");
}

static void TestFollowsCaret(App& app) {
    app.Reset();
    app.Keys("ni");
    RECT a = CandRect();
    app.store.Scroll(120, 40);
    Pump(200);
    RECT b = CandRect();
    Check(b.left - a.left == 120 && b.top - a.top == 40, "window follows a scrolled document");
    app.store.Scroll(-120, -40);
    Pump(200);
    Check(CandRect().left == a.left, "and follows it back");
}

static void TestSuggestions(App& app, const std::wstring& shots) {
    app.Reset();
    app.Keys("zhongguo ");
    std::wstring first = app.store.text;
    auto next = Associate(first);
    Check(first == L"中国" && !next.empty(), "committed 中国");
    Check(CandVisible(), "suggestions shown after a commit");
    Shot(shots, L"assoc");
    app.Keys("1");
    Check(!next.empty() && app.store.text == first + next[0], "digit takes a suggestion");
    app.Keys("^");
    Check(!CandVisible(), "escape closes suggestions");
    app.Keys("1");
    Check(!next.empty() && app.store.text == first + next[0] + L"1", "then digits reach the document");
    app.Reset();
    app.Keys("zhongguo ");
    app.Keys("ni");
    Check(app.store.text == L"中国ni", "typing a letter leaves suggestions and composes");
}

static void Mouse(UINT msg, int x, int y) {
    PostMessageW(Cand(), msg, 0, MAKELPARAM(x, y));
    Pump(60);
}

static void TestDragSuggestions(App& app) {
    app.Reset();
    app.Keys("ni");
    const RECT typing = CandRect();
    app.Reset();
    app.Keys("zhongguo ");
    const RECT before = CandRect();
    Check(before.bottom - before.top < (typing.bottom - typing.top) * 2 / 3, "suggestion popup is much lower than the candidate window");

    const std::wstring text = app.store.text;
    const int x = (before.right - before.left) / 2, y = (before.bottom - before.top) / 2;  // on a word
    Mouse(WM_LBUTTONDOWN, x, y);
    Mouse(WM_MOUSEMOVE, x + 90, y + 70);
    Mouse(WM_LBUTTONUP, x, y);
    RECT moved = CandRect();
    Check(moved.left - before.left == 90 && moved.top - before.top == 70, "suggestions can be dragged");
    Check(CandVisible() && app.store.text == text, "dragging does not take a word");

    Mouse(WM_LBUTTONDOWN, x, y);
    Pump(5300);
    Check(CandVisible(), "suggestions do not expire while held");
    Mouse(WM_LBUTTONUP, x, y);
    RECT next = CandRect();
    Check(app.store.text.size() > text.size(), "a click without movement still takes a word");
    Check(CandVisible() && next.left == moved.left && next.top == moved.top, "the next suggestions stay where they were dragged");

    app.Reset();
    app.Keys("zhongguo ");
    Check(CandRect().left == before.left && CandRect().top == before.top, "a new word brings suggestions back to the caret");
}

static void TestTerminationAndPlacement(App& app, const std::wstring& shots) {
    app.Reset();
    app.Keys("ni");
    ITfContextOwnerCompositionServices* owner = nullptr;
    app.ctx->QueryInterface(IID_ITfContextOwnerCompositionServices, (void**)&owner);
    if (owner) { owner->TerminateComposition(nullptr); owner->Release(); }
    Pump(150);
    Check(app.store.text == L"ni" && !app.Underlined() && !CandVisible(), "application ending the composition leaves plain text");

    MONITORINFO mi = {sizeof(mi)};
    GetMonitorInfo(MonitorFromPoint(app.store.origin, MONITOR_DEFAULTTOPRIMARY), &mi);
    POINT saved = app.store.origin;
    app.store.origin = {mi.rcWork.right - 60, mi.rcWork.bottom - 30};
    app.Reset();
    app.Keys("ni");
    RECT r = CandRect();
    Check(r.bottom < mi.rcWork.bottom && r.left < app.store.origin.x && r.right < mi.rcWork.right + 40, "window stays on screen, above the line");
    app.store.origin = saved;

    app.Reset();
    BOOL eaten = FALSE;
    app.ime->OnPreservedKey(app.ctx, GUID_PK_Cycle, &eaten);
    Pump(100);
    Check(eaten && CandVisible(), "Ctrl+~ announces the new mode");
    Check(abs(CandRect().left - app.store.origin.x) < 60, "announcement appears at the text caret");
    Shot(shots, L"toast");
    app.Keys("wq ");
    Check(app.store.text == First("wq", 1), "Ctrl+~ cycles to Wubi 86");
    app.Reset();
    app.ime->OnPreservedKey(app.ctx, GUID_PK_Cycle, &eaten);
    app.Keys("wq ");
    Check(app.store.text == First("wq", 2), "second Ctrl+~ cycles to Wubi 98");
    app.Reset();
    app.ime->OnPreservedKey(app.ctx, GUID_PK_Cycle, &eaten);
    app.Keys("nihao ");
    Check(app.store.text == First("nihao", 0), "third Ctrl+~ cycles back to Pinyin");
}

static void Click(int x, int y) {
    PostMessageW(Cand(), WM_LBUTTONUP, 0, MAKELPARAM(x, y));
    Pump(200);
}

static void TestMouse(App& app) {
    UINT dx = 96, dy = 96;
    GetDpiForMonitor(MonitorFromWindow(Cand(), MONITOR_DEFAULTTOPRIMARY), MDT_EFFECTIVE_DPI, &dx, &dy);
    app.Reset();
    app.Keys("shi");
    // first candidate: margin 14 + padding 8 from the left, header 34 + half a row from the margin
    Click(MulDiv(36, dx, 96), MulDiv(64, dx, 96));
    Check(app.store.text == First("shi"), "click commits a candidate");
    Check(GetForegroundWindow() != Cand(), "click does not take focus");
    app.Reset();
    app.Keys("shi");
    RECT r = CandRect();
    Click(r.right - r.left - MulDiv(14 + 8 + 11, dx, 96), MulDiv(64, dx, 96));  // the next-page arrow
    app.Keys("1");
    Check(app.store.text == Nth("shi", 9), "clicking the arrow turns the page");
}

static void TestModesAndTrayButton(App& app, const std::wstring& shots) {
    app.Reset();
    ITfLangBarItemMgr* mgr = nullptr;
    ITfLangBarItem* item = nullptr;
    ITfLangBarItemButton* button = nullptr;
    if (FAILED(app.tm->QueryInterface(IID_ITfLangBarItemMgr, (void**)&mgr)))
        CoCreateInstance(CLSID_TF_LangBarItemMgr, nullptr, CLSCTX_INPROC_SERVER, IID_ITfLangBarItemMgr, (void**)&mgr);
    if (mgr && mgr->GetItem(kLbiInputMode, &item) == S_OK) item->QueryInterface(IID_ITfLangBarItemButton, (void**)&button);
    Check(button != nullptr, "mode button is on the language bar");
    if (button) {
        auto label = [&] { BSTR s = nullptr; button->GetText(&s); std::wstring r = s ? s : L""; SysFreeString(s); return r; };
        HICON icon = nullptr;
        button->GetIcon(&icon);
        Check(icon != nullptr, "mode button has an icon");
        if (icon) DestroyIcon(icon);
        POINT pt = {0, 0};
        RECT area = {0, 0, 0, 0};
        button->OnClick(TF_LBI_CLK_LEFT, pt, &area);
        Pump(100);
        Check(label() == L"英文", "button click switches to English");
        app.Keys("ni");
        Check(app.store.text == L"ni" && !CandVisible(), "English mode passes keys through");
        app.store.Clear();
        app.Keys("!");
        Check(label() == L"中文", "Shift switches back");
        Check(!CandVisible(), "Shift shows no popup");
        button->OnMenuSelect(kCmdWubi86);
        app.Keys("wq");
        Shot(shots, L"wubi");
        app.Keys(" ");
        Check(app.store.text == First("wq", 1), "menu selects Wubi 86");
        button->OnMenuSelect(kCmdPinyin);
        button->OnMenuSelect(kCmdAssoc);  // off
        app.Reset();
        app.Keys("zhongguo ");
        Check(!CandVisible(), "suggestions can be switched off");
        button->OnMenuSelect(kCmdAssoc);
        button->Release();
    }
    if (item) item->Release();
    if (mgr) mgr->Release();
    DWORD saved = 2;
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\QCOM-IME", L"Mode", REG_DWORD, &saved, sizeof(saved));
    app.ime->OnActivated(CLSID_QCOM_IME, GUID_QCOM_IMEProfile, TRUE);
    app.Reset();
    app.Keys("wq ");
    Check(app.store.text == First("wq", 2), "activation picks up a saved Wubi 98 mode");
    saved = 0;
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\QCOM-IME", L"Mode", REG_DWORD, &saved, sizeof(saved));
    app.ime->OnActivated(CLSID_QCOM_IME, GUID_QCOM_IMEProfile, TRUE);
}

static void TestOtherFieldsAndPrograms(App& app) {
    Store other;  // a second edit box in the same program
    other.hwnd = app.store.hwnd;
    other.origin = {160, 320};
    ITfDocumentMgr* dm = nullptr;
    ITfContext* ctx = nullptr;
    TfEditCookie cookie;
    if (FAILED(app.tm->CreateDocumentMgr(&dm)) || FAILED(dm->CreateContext(app.cid, 0, static_cast<ITextStoreACP*>(&other), &ctx, &cookie)) ||
        FAILED(dm->Push(ctx))) { Check(false, "second field setup"); return; }

    app.Reset();
    app.Keys("zhongguo ");
    BOOL eaten = TRUE;
    app.ime->OnTestKeyDown(ctx, '1', 1, &eaten);
    Check(!eaten && !CandVisible(), "a digit typed in another field is not taken by suggestions");

    app.Reset();
    app.Keys("zhongguo ");
    app.ime->OnSetFocus(dm, app.dm);  // TSF sends this only while the program is in the foreground
    Check(!CandVisible(), "moving to another field hides suggestions");

    DWORD off = 0;  // what the menu of another program writes
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\QCOM-IME", L"Assoc", REG_DWORD, &off, sizeof(off));
    app.Reset();
    app.Keys("zhongguo ");
    Check(!CandVisible(), "suggestions switched off in another program stay off here");
    RegDeleteKeyValueW(HKEY_CURRENT_USER, L"Software\\QCOM-IME", L"Assoc");

    app.Reset();
    app.Keys("ni");
    DWORD saved = 1;
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\QCOM-IME", L"Mode", REG_DWORD, &saved, sizeof(saved));
    app.ime->OnActivated(CLSID_QCOM_IME, GUID_QCOM_IMEProfile, TRUE);
    Pump(100);
    Check(app.store.text.empty() && !CandVisible(), "re-activation drops the unfinished letters");
    app.Keys("wq ");
    Check(app.store.text == First("wq", 1), "typing continues in the newly saved mode");
    saved = 0;
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\QCOM-IME", L"Mode", REG_DWORD, &saved, sizeof(saved));
    app.ime->OnActivated(CLSID_QCOM_IME, GUID_QCOM_IMEProfile, TRUE);

    dm->Pop(TF_POPF_ALL);
    ctx->Release();
    dm->Release();
}

static void TestInstalledSubsets(App& app) {
    BOOL eaten = FALSE;
    // Subset 1: Pinyin + Wubi 98 installed (Wubi 86 not installed) -> Ctrl+~ skips Wubi 86
    g_installedOverride = 1 | 4;
    RegDeleteKeyValueW(HKEY_CURRENT_USER, L"Software\\QCOM-IME", L"Mode");
    app.ime->OnActivated(CLSID_QCOM_IME, GUID_QCOM_IMEProfile, TRUE);
    app.Reset();
    app.ime->OnPreservedKey(app.ctx, GUID_PK_Cycle, &eaten);
    app.Keys("gg ");
    Check(app.store.text == First("gg", 2), "Ctrl+~ jumps straight to Wubi 98 when Wubi 86 is not installed");
    app.Reset();
    app.ime->OnPreservedKey(app.ctx, GUID_PK_Cycle, &eaten);
    app.Keys("nihao ");
    Check(app.store.text == First("nihao", 0), "Ctrl+~ cycles back to Pinyin");

    // Subset 2: Only Wubi 86 installed -> starts in Wubi 86 and Ctrl+~ stays in Wubi 86
    g_installedOverride = 2;
    RegDeleteKeyValueW(HKEY_CURRENT_USER, L"Software\\QCOM-IME", L"Mode");
    app.ime->OnActivated(CLSID_QCOM_IME, GUID_QCOM_IMEProfile, TRUE);
    app.Reset();
    app.Keys("wq ");
    Check(app.store.text == First("wq", 1), "single-scheme Wubi 86 installation starts in Wubi 86");
    app.Reset();
    app.ime->OnPreservedKey(app.ctx, GUID_PK_Cycle, &eaten);
    app.Keys("wq ");
    Check(app.store.text == First("wq", 1), "Ctrl+~ stays in Wubi 86 when it is the only installed scheme");

    // Cross-program Mode sync via registry when all three are available
    g_installedOverride = 0;
    DWORD m98 = 2;
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\QCOM-IME", L"Mode", REG_DWORD, &m98, sizeof(m98));
    app.Reset();
    app.Keys("gg ");
    Check(app.store.text == First("gg", 2), "mode switched in another program is picked up automatically");
    RegDeleteKeyValueW(HKEY_CURRENT_USER, L"Software\\QCOM-IME", L"Mode");
    app.ime->OnActivated(CLSID_QCOM_IME, GUID_QCOM_IMEProfile, TRUE);
}

// An installed input method must not join the test: only the TextService built in here may run.
static HRESULT ActivateWithoutInstalledTips(ITfThreadMgr* tm, TfClientId& cid) {
    ITfThreadMgrEx* ex = nullptr;
    HRESULT hr = tm->QueryInterface(IID_ITfThreadMgrEx, (void**)&ex);
    if (SUCCEEDED(hr)) { hr = ex->ActivateEx(&cid, TF_TMAE_NOACTIVATETIP); ex->Release(); }
    return hr;
}

int wmain(int argc, wchar_t** argv) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    g_hInst = GetModuleHandleW(nullptr);  // for window classes; dictionaries come from data\ (repo_data.h)
    std::wstring shots = argc > 1 ? argv[1] : L"";
    DWORD assocSaved = UserSetting(L"Software\\QCOM-IME", L"Assoc", 2);
    DWORD modeSaved = UserSetting(L"Software\\QCOM-IME", L"Mode", 99);
    RegDeleteKeyValueW(HKEY_CURRENT_USER, L"Software\\QCOM-IME", L"Assoc");
    RegDeleteKeyValueW(HKEY_CURRENT_USER, L"Software\\QCOM-IME", L"Mode");
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    App app;
    WNDCLASSW wc = {};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = g_hInst;
    wc.hbrBackground = (HBRUSH)GetStockObject(WHITE_BRUSH);
    wc.lpszClassName = L"QcomImeUiTestHost";
    RegisterClassW(&wc);
    HWND host = CreateWindowExW(WS_EX_TOPMOST, wc.lpszClassName, L"QCOM-IME UI test", WS_POPUP | WS_VISIBLE, 60, 60, 1500, 600,
                                nullptr, nullptr, g_hInst, nullptr);
    SetForegroundWindow(host);
    SetFocus(host);
    app.store.hwnd = host;
    app.store.origin = {160, 160};

    TfEditCookie cookie;
    bool ready = SUCCEEDED(CoCreateInstance(CLSID_TF_ThreadMgr, nullptr, CLSCTX_INPROC_SERVER, IID_ITfThreadMgr, (void**)&app.tm)) &&
                 SUCCEEDED(ActivateWithoutInstalledTips(app.tm, app.cid)) && SUCCEEDED(app.tm->CreateDocumentMgr(&app.dm)) &&
                 SUCCEEDED(app.dm->CreateContext(app.cid, 0, static_cast<ITextStoreACP*>(&app.store), &app.ctx, &cookie)) &&
                 SUCCEEDED(app.dm->Push(app.ctx)) && SUCCEEDED(app.tm->SetFocus(app.dm));
    Check(ready, "TSF host setup");
    if (ready) {
        app.ime = new TextService();
        app.ime->ActivateEx(app.tm, app.cid, 0);
        Pump(200);
        TestSegmentAndAssociate();
        TestComposeAndCommit(app, shots);
        TestFollowsCaret(app);
        TestSuggestions(app, shots);
        TestDragSuggestions(app);
        TestTerminationAndPlacement(app, shots);
        TestMouse(app);
        TestModesAndTrayButton(app, shots);
        TestOtherFieldsAndPrograms(app);
        TestInstalledSubsets(app);
        app.ime->Deactivate();
        Check(!Cand(), "window destroyed on deactivate");
        app.ime->Release();
        app.dm->Pop(TF_POPF_ALL);
        app.ctx->Release();
        app.dm->Release();
        app.tm->Deactivate();
        app.tm->Release();
    }
    DestroyWindow(host);
    if (assocSaved != 2) RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\QCOM-IME", L"Assoc", REG_DWORD, &assocSaved, sizeof(assocSaved));
    else RegDeleteKeyValueW(HKEY_CURRENT_USER, L"Software\\QCOM-IME", L"Assoc");
    if (modeSaved != 99) RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\QCOM-IME", L"Mode", REG_DWORD, &modeSaved, sizeof(modeSaved));
    else RegDeleteKeyValueW(HKEY_CURRENT_USER, L"Software\\QCOM-IME", L"Mode");
    CoUninitialize();
    printf("pass=%d fail=%d\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
