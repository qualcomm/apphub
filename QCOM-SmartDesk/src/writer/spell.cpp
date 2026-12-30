// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
#include "spell.h"
#include <objbase.h>
#include <spellcheck.h>

namespace qcsd {

Speller::~Speller() {
  if (checker_) ((ISpellChecker*)checker_)->Release();
}

bool Speller::Ready() {
  if (checker_) return true;
  if (tried_) return false;
  tried_ = true;
  ISpellCheckerFactory* f = nullptr;
  if (FAILED(CoCreateInstance(__uuidof(SpellCheckerFactory), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) || !f) return false;
  wchar_t loc[LOCALE_NAME_MAX_LENGTH] = {0};
  GetUserDefaultLocaleName(loc, LOCALE_NAME_MAX_LENGTH);
  const wchar_t* cands[] = {loc, L"en-US", L"en-GB"};
  for (auto c : cands) {
    if (!c[0]) continue;
    BOOL ok = FALSE;
    if (SUCCEEDED(f->IsSupported(c, &ok)) && ok) {
      ISpellChecker* sc = nullptr;
      if (SUCCEEDED(f->CreateSpellChecker(c, &sc)) && sc) { checker_ = sc; lang_ = c; break; }
    }
  }
  f->Release();
  return checker_ != nullptr;
}

std::vector<std::pair<int, int>> Speller::Errors(const std::wstring& text) {
  std::vector<std::pair<int, int>> out;
  if (!Ready() || text.empty()) return out;
  IEnumSpellingError* en = nullptr;
  if (FAILED(((ISpellChecker*)checker_)->Check(text.c_str(), &en)) || !en) return out;
  ISpellingError* e = nullptr;
  while (en->Next(&e) == S_OK && e) {
    ULONG s = 0, n = 0;
    CORRECTIVE_ACTION a = CORRECTIVE_ACTION_NONE;
    e->get_StartIndex(&s);
    e->get_Length(&n);
    e->get_CorrectiveAction(&a);
    if (a != CORRECTIVE_ACTION_NONE) out.push_back({(int)s, (int)n});
    e->Release();
    e = nullptr;
  }
  en->Release();
  return out;
}

bool Speller::IsWrong(const std::wstring& word) {
  if (word.empty()) return false;
  auto e = Errors(word);
  return !e.empty();
}

std::vector<std::wstring> Speller::Suggest(const std::wstring& word, size_t max) {
  std::vector<std::wstring> out;
  if (!Ready() || word.empty()) return out;
  IEnumString* es = nullptr;
  if (FAILED(((ISpellChecker*)checker_)->Suggest(word.c_str(), &es)) || !es) return out;
  LPOLESTR s = nullptr;
  ULONG got = 0;
  while (out.size() < max && es->Next(1, &s, &got) == S_OK && got == 1) {
    out.push_back(s);
    CoTaskMemFree(s);
  }
  es->Release();
  return out;
}

void Speller::Add(const std::wstring& word) {
  if (Ready()) ((ISpellChecker*)checker_)->Add(word.c_str());
}
void Speller::Ignore(const std::wstring& word) {
  if (Ready()) ((ISpellChecker*)checker_)->Ignore(word.c_str());
}

}  // namespace qcsd
