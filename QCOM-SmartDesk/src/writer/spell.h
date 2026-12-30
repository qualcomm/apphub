// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// Thin wrapper over the Windows spell checking API (ISpellChecker, Windows 8+).
#pragma once
#include "../common/util.h"

namespace qcsd {

class Speller {
 public:
  Speller() = default;
  Speller(const Speller&) = delete;
  Speller& operator=(const Speller&) = delete;
  ~Speller();
  bool Ready();  // lazily creates the checker for the user language (falls back to en-US)
  // Misspelled ranges of text: (start, length) in characters.
  std::vector<std::pair<int, int>> Errors(const std::wstring& text);
  bool IsWrong(const std::wstring& word);
  std::vector<std::wstring> Suggest(const std::wstring& word, size_t max = 6);
  void Add(const std::wstring& word);     // user dictionary
  void Ignore(const std::wstring& word);  // this session
  std::wstring Language() const { return lang_; }

 private:
  void* checker_ = nullptr;  // ISpellChecker*
  bool tried_ = false;
  std::wstring lang_;
};

}  // namespace qcsd
