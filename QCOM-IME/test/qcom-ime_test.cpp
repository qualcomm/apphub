// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause

// End-to-end TSF test harness for QCOM-IME.
//   qcom-ime_test.exe <mode 0|1|2|x> <keys> [hotkey]
//   Activates the registered QCOM-IME profile for this process, types <keys> into a RichEdit via
//   ITfKeystrokeMgr::KeyDown, prints committed text as code points.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <msctf.h>
#include <richedit.h>
#include <stdio.h>
#include <string>
#include <stdlib.h>
#include <wchar.h>

static const CLSID CLSID_QCOM_IME = {0x5b0a7f10, 0x8c3e, 0x4e5b, {0x9d, 0x21, 0x0a, 0x6c, 0x4e, 0x7d, 0x1a, 0x01}};
static const GUID GUID_Profile = {0x5b0a7f10, 0x8c3e, 0x4e5b, {0x9d, 0x21, 0x0a, 0x6c, 0x4e, 0x7d, 0x1a, 0x02}};
static const GUID GUID_PK1 = {0x5b0a7f10, 0x8c3e, 0x4e5b, {0x9d, 0x21, 0x0a, 0x6c, 0x4e, 0x7d, 0x1a, 0x03}};
static const GUID GUID_PK2 = {0x5b0a7f10, 0x8c3e, 0x4e5b, {0x9d, 0x21, 0x0a, 0x6c, 0x4e, 0x7d, 0x1a, 0x04}};

static void Pump(int ms) {
    DWORD end = GetTickCount() + ms;
    MSG m;
    while (GetTickCount() < end) {
        while (PeekMessage(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessage(&m); }
        Sleep(10);
    }
}

static void ForceFg(HWND w) {
    HWND fg = GetForegroundWindow();
    DWORD ft = fg ? GetWindowThreadProcessId(fg, nullptr) : 0, me = GetCurrentThreadId();
    if (ft && ft != me) AttachThreadInput(me, ft, TRUE);
    AllowSetForegroundWindow(ASFW_ANY);
    SetWindowPos(w, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    BringWindowToTop(w); SetForegroundWindow(w); SetActiveWindow(w); SetFocus(w);
    if (ft && ft != me) AttachThreadInput(me, ft, FALSE);
}

#define CHECK(x, what) do { HRESULT _h = (x); if (FAILED(_h)) { printf("FAIL %s hr=0x%08lx\n", what, (unsigned long)_h); goto done; } } while (0)

int wmain(int argc, wchar_t** argv) {
    ITfThreadMgr* tm = nullptr;
    ITfInputProcessorProfileMgr* pm = nullptr;
    ITfKeystrokeMgr* km = nullptr;
    HWND ed = nullptr;
    TfClientId cid = 0;
    int rc = 1;
    bool wasDisabled = false;
    ITfKeyEventSink* snk = nullptr;
    const wchar_t* modeArg = argc > 1 ? argv[1] : L"x";
    const wchar_t* keys = argc > 2 ? argv[2] : L"";
    bool hotkey = argc > 3 && !wcscmp(argv[3], L"hotkey");
#if defined(_M_ARM64)
    printf("proc=arm64 ");
#elif defined(_M_X64)
    printf("proc=x64 ");
#else
    printf("proc=x86 ");
#endif
    int mode = wcscmp(modeArg, L"x") ? _wtoi(modeArg) : 0;
    const GUID profile = GUID_Profile;
    if (wcscmp(modeArg, L"x")) {  // 0 Pinyin, 1 Wubi 86, 2 Wubi 98
        DWORD v = (DWORD)mode;
        RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\QCOM-IME", L"Mode", REG_DWORD, &v, sizeof(v));
    }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    LoadLibraryW(L"Msftedit.dll");
    CHECK(CoCreateInstance(CLSID_TF_ThreadMgr, nullptr, CLSCTX_INPROC_SERVER, IID_ITfThreadMgr, (void**)&tm), "ThreadMgr");
    CHECK(tm->Activate(&cid), "tm.Activate");
    CHECK(tm->QueryInterface(IID_ITfKeystrokeMgr, (void**)&km), "KeystrokeMgr");

    {   // the IME COM object itself must be creatable in this process
        IUnknown* u = nullptr;
        HRESULT h = CoCreateInstance(CLSID_QCOM_IME, nullptr, CLSCTX_INPROC_SERVER, IID_IUnknown, (void**)&u);
        printf("com_create=0x%08lx ", (unsigned long)h);
        if (FAILED(h)) { printf("FAIL\n"); goto done; }
        u->Release();
    }

    ed = CreateWindowExW(0, L"RICHEDIT50W", L"", WS_OVERLAPPEDWINDOW | WS_VISIBLE | ES_MULTILINE, 100, 100, 600, 200, nullptr, nullptr, nullptr, nullptr);
    if (!ed) { printf("FAIL richedit\n"); goto done; }
    SendMessageW(ed, EM_SETEDITSTYLE, SES_USECTF, SES_USECTF);
    ShowWindow(ed, SW_SHOW); ForceFg(ed);
    Pump(300);

    if (const wchar_t* dll = _wgetenv(L"QCOM_IME_DLL")) {   // direct mode: load a specific DLL, no registration needed
        HMODULE hm = LoadLibraryW(dll);
        typedef HRESULT(WINAPI * GCO)(REFCLSID, REFIID, void**);
        GCO gco = hm ? (GCO)GetProcAddress(hm, "DllGetClassObject") : nullptr;
        IClassFactory* cf = nullptr; ITfTextInputProcessorEx* tip = nullptr;
        printf("direct_load=%d ", hm != nullptr);
        if (!gco || FAILED(gco(CLSID_QCOM_IME, IID_IClassFactory, (void**)&cf)) || FAILED(cf->CreateInstance(nullptr, IID_ITfTextInputProcessorEx, (void**)&tip))) { printf("FAIL direct create\n"); goto done; }
        CHECK(tip->ActivateEx(tm, cid, 0), "ActivateEx");
        CHECK(tip->QueryInterface(IID_ITfKeyEventSink, (void**)&snk), "QI sink");
        {
            ITfActiveLanguageProfileNotifySink* ps = nullptr;
            if (SUCCEEDED(tip->QueryInterface(IID_ITfActiveLanguageProfileNotifySink, (void**)&ps))) {
                ps->OnActivated(CLSID_QCOM_IME, profile, TRUE);
                ps->Release();
            }
        }
        Pump(300); SetFocus(ed); Pump(200);
        goto typing;
    }
    CHECK(CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER, IID_ITfInputProcessorProfileMgr, (void**)&pm), "ProfileMgr");
    {
        ITfInputProcessorProfiles* pf = nullptr;
        if (SUCCEEDED(pm->QueryInterface(IID_ITfInputProcessorProfiles, (void**)&pf))) {
            BOOL en = FALSE;
            pf->IsEnabledLanguageProfile(CLSID_QCOM_IME, 0x0804, profile, &en);
            printf("was_enabled_in_user_list=%d ", en);
            if (!en) { HRESULT h = pf->EnableLanguageProfile(CLSID_QCOM_IME, 0x0804, profile, TRUE); printf("enable_hr=0x%08lx ", (unsigned long)h); wasDisabled = true; }
            pf->Release();
        }
    }
    CHECK(pm->ActivateProfile(TF_PROFILETYPE_INPUTPROCESSOR, 0x0804, CLSID_QCOM_IME, profile, nullptr,
                              TF_IPPMF_FORPROCESS | TF_IPPMF_DONTCARECURRENTINPUTLANGUAGE), "ActivateProfile");
    Pump(500);
    ForceFg(ed); Pump(200);
    {
        TF_INPUTPROCESSORPROFILE cur = {};
        HRESULT h = pm->GetActiveProfile(GUID_TFCAT_TIP_KEYBOARD, &cur);
        printf("active_is_qcom_ime=%d ", SUCCEEDED(h) && cur.clsid == CLSID_QCOM_IME);
    }
typing:
    {
        BOOL r1 = FALSE, r2 = FALSE;
        TF_PRESERVEDKEY k1 = {VK_OEM_3, TF_MOD_CONTROL | TF_MOD_SHIFT}, k2 = {VK_OEM_3, TF_MOD_CONTROL};
        km->IsPreservedKey(GUID_PK1, &k1, &r1);
        km->IsPreservedKey(GUID_PK2, &k2, &r2);
        printf("preserved_ctrl_shift_tilde=%d preserved_ctrl_tilde=%d ", r1, r2);
    }
    if (hotkey) {
        ITfDocumentMgr* dm = nullptr; ITfContext* ctx = nullptr;
        tm->GetFocus(&dm);
        if (dm) dm->GetTop(&ctx);
        BOOL eaten = FALSE;
        HRESULT h = E_FAIL;
        if (snk) h = snk->OnPreservedKey(ctx, GUID_PK1, &eaten);
        else if (ctx) h = km->SimulatePreservedKey(ctx, GUID_PK1, &eaten);
        Pump(200);
        printf("hotkey: ctx=%d hr=0x%08lx eaten=%d ", ctx != nullptr, (unsigned long)h, eaten);
        if (ctx) ctx->Release();
        if (dm) dm->Release();
    }
    {
        printf("keystate ctrl=%d shift=%d alt=%d ", !!(GetKeyState(VK_CONTROL)&0x8000), !!(GetKeyState(VK_SHIFT)&0x8000), !!(GetKeyState(VK_MENU)&0x8000));
        CLSID fg = {}; HRESULT hf = km->GetForeground(&fg);
        printf("fg_sink_is_qcom_ime=%d(hr=0x%08lx) ", SUCCEEDED(hf) && fg == CLSID_QCOM_IME, (unsigned long)hf);
        ITfDocumentMgr* fd = nullptr; tm->GetFocus(&fd);
        printf("focus_docmgr=%d fg=%d focus_is_edit=%d ", fd != nullptr, GetForegroundWindow() == ed, GetFocus() == ed);
        if (fd) fd->Release();
    }
    for (const wchar_t* c = keys; *c; c++) {
        WPARAM vk; BOOL eaten = FALSE;
        if (*c == L' ') vk = VK_SPACE;
        else if (*c == L'\r') vk = VK_RETURN;
        else if (*c >= L'a' && *c <= L'z') vk = (WPARAM)(*c - L'a' + 'A');
        else vk = (WPARAM)*c;
        BOOL te = FALSE; HRESULT h = S_OK;
        if (snk) {
            ITfDocumentMgr* dm = nullptr; ITfContext* ctx = nullptr;
            tm->GetFocus(&dm); if (dm) dm->GetTop(&ctx);
            snk->OnTestKeyDown(ctx, vk, 1, &te);
            h = snk->OnKeyDown(ctx, vk, 1, &eaten);
            snk->OnKeyUp(ctx, vk, 1 | (1u << 31), &eaten);
            if (ctx) ctx->Release(); if (dm) dm->Release();
        } else if (_wgetenv(L"QCOM_IME_KM")) {
            km->TestKeyDown(vk, 1, &te);
            h = km->KeyDown(vk, 1, &eaten);
            km->KeyUp(vk, 1 | (1u << 31), &eaten);
        } else {
            INPUT in[2] = {};
            in[0].type = in[1].type = INPUT_KEYBOARD;
            in[0].ki.wVk = in[1].ki.wVk = (WORD)vk;
            in[0].ki.wScan = in[1].ki.wScan = (WORD)MapVirtualKeyW((UINT)vk, MAPVK_VK_TO_VSC);
            in[1].ki.dwFlags = KEYEVENTF_KEYUP;
            ForceFg(ed);
            if (GetForegroundWindow() != ed) { printf("[skip SendInput: test window not foreground] "); continue; }
            SendInput(2, in, sizeof(INPUT));
        }
        if (getenv("QCOM_IME_VERBOSE")) printf("[key %c test=%d eaten=%d hr=0x%08lx] ", (char)*c, te, eaten, (unsigned long)h);
        Pump(120);
    }
    Pump(400);
    if (argc > 2 && *keys) {
        HWND cw = FindWindowW(L"QcomImeCandWnd", nullptr);
        printf("candwnd=%d ", cw && IsWindowVisible(cw));
        wchar_t cap[16] = L"";
        // composition text still pending? read edit text now (committed + inline)
        wchar_t buf[256] = L"";
        GetWindowTextW(ed, buf, 256);
        printf("text=");
        for (wchar_t* p = buf; *p; p++) printf("U+%04X ", (unsigned)*p);
        printf("\n");
        (void)cap;
    } else printf("\n");
    rc = 0;
done:
    if (wasDisabled && pm) {
        ITfInputProcessorProfiles* pf = nullptr;
        if (SUCCEEDED(pm->QueryInterface(IID_ITfInputProcessorProfiles, (void**)&pf))) {
            pf->EnableLanguageProfile(CLSID_QCOM_IME, 0x0804, profile, FALSE);
            pf->Release();
        }
    }
    if (snk) snk->Release();
    if (pm) pm->Release();
    if (km) km->Release();
    if (tm) { tm->Deactivate(); tm->Release(); }
    if (ed) DestroyWindow(ed);
    CoUninitialize();
    return rc;
}
