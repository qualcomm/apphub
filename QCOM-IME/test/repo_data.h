// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause

// For the tests that compile qcom-ime.cpp in: they read the dictionaries in data\ directly, not copies of them.
// Include this instead of qcom-ime.cpp. The test executable may be anywhere inside the repository.
#pragma once
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlwapi.h>
#include <string>

// Repository root: the closest folder above the executable that holds data\dict.txt.
static std::wstring RepoRoot() {
    wchar_t p[MAX_PATH];
    GetModuleFileNameW(nullptr, p, MAX_PATH);
    while (PathRemoveFileSpecW(p)) {
        std::wstring root = p;
        if (GetFileAttributesW((root + L"\\data\\dict.txt").c_str()) != INVALID_FILE_ATTRIBUTES) return root;
    }
    return L"";
}

// qcom-ime.cpp looks for its dictionaries next to its own module, so report a module inside data\.
static DWORD TestModuleFileName(HMODULE, wchar_t* path, DWORD size) {
    lstrcpynW(path, (RepoRoot() + L"\\data\\test.exe").c_str(), size);
    return lstrlenW(path);
}
#define GetModuleFileNameW TestModuleFileName
#include "../src/qcom-ime.cpp"
#undef GetModuleFileNameW
