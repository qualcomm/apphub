// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause

// Engine test: compiles qcom-ime.cpp into the test and checks Query() against expected top candidates.
#include "repo_data.h"
#include <stdio.h>

static std::wstring U8(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

int main() {
    std::ifstream f((RepoRoot() + L"\\test\\tests.txt").c_str(), std::ios::binary);
    if (!f.is_open()) { printf("test\\tests.txt not found\n"); return 1; }
    std::string line;
    int pass[3] = {0, 0, 0}, fail[3] = {0, 0, 0}, shown = 0;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t a = line.find('\t'), b = line.find('\t', a + 1);
        if (a == std::string::npos || b == std::string::npos) continue;
        int mode = atoi(line.c_str());
        std::string code = line.substr(a + 1, b - a - 1);
        std::wstring want = U8(line.substr(b + 1));
        std::vector<Cand> out;
        Query(code, out, mode);
        if (!out.empty() && out[0].text == want) pass[mode]++;
        else { fail[mode]++; if (shown++ < 8) printf("FAIL mode=%d code=%s got=%ls want=%ls\n", mode, code.c_str(), out.empty() ? L"(none)" : out[0].text.c_str(), want.c_str()); }
    }
    // behaviours: unknown code gives no candidates; prefix split gives a shorter match; completion for partial syllable
    std::vector<Cand> o;
    Query("qqqqqq", o, 0); int none = o.empty();
    Query("nihaozz", o, 0); bool split = !o.empty() && o[0].len == 5;
    Query("zhongg", o, 0); bool compl_ = !o.empty();
    Query("wq", o, 1); bool w86 = !o.empty();
    Query("wq", o, 2); bool w98 = !o.empty();
    bool extras = Segment("nihao") == L"ni'hao" && !Associate(L"\u4e2d\u56fd").empty();
#if defined(_M_ARM64)
    const char* arch = "arm64";
#elif defined(_M_X64)
    const char* arch = "x64";
#else
    const char* arch = "x86";
#endif
    printf("[%s] pinyin pass=%d fail=%d | wubi86 pass=%d fail=%d | wubi98 pass=%d fail=%d | unknown_empty=%d prefix_split=%d completion=%d wq86=%d wq98=%d segment_assoc=%d\n",
           arch, pass[0], fail[0], pass[1], fail[1], pass[2], fail[2], none, split, compl_, w86, w98, extras);
    return (fail[0] + fail[1] + fail[2] || !extras) ? 1 : 0;
}
