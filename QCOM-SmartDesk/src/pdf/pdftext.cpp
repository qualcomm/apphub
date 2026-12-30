// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// Text extraction, search and selection helpers (see pdftext.h).
#include "pdftext.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cwctype>
#include <set>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace qcsd::pdf {

namespace {

// ---------------------------------------------------------------- encodings / glyph names

struct NameU { const char* n; uint16_t u; };
const NameU kNames[] = {
  {"space", 0x20}, {"exclam", 0x21}, {"quotedbl", 0x22}, {"numbersign", 0x23}, {"dollar", 0x24}, {"percent", 0x25}, {"ampersand", 0x26},
  {"quotesingle", 0x27}, {"quoteright", 0x2019}, {"parenleft", 0x28}, {"parenright", 0x29}, {"asterisk", 0x2A}, {"plus", 0x2B}, {"comma", 0x2C},
  {"hyphen", 0x2D}, {"period", 0x2E}, {"slash", 0x2F}, {"zero", 0x30}, {"one", 0x31}, {"two", 0x32}, {"three", 0x33}, {"four", 0x34},
  {"five", 0x35}, {"six", 0x36}, {"seven", 0x37}, {"eight", 0x38}, {"nine", 0x39}, {"colon", 0x3A}, {"semicolon", 0x3B}, {"less", 0x3C},
  {"equal", 0x3D}, {"greater", 0x3E}, {"question", 0x3F}, {"at", 0x40}, {"bracketleft", 0x5B}, {"backslash", 0x5C}, {"bracketright", 0x5D},
  {"asciicircum", 0x5E}, {"underscore", 0x5F}, {"grave", 0x60}, {"quoteleft", 0x2018}, {"braceleft", 0x7B}, {"bar", 0x7C}, {"braceright", 0x7D},
  {"asciitilde", 0x7E}, {"exclamdown", 0xA1}, {"cent", 0xA2}, {"sterling", 0xA3}, {"fraction", 0x2044}, {"yen", 0xA5}, {"florin", 0x192},
  {"section", 0xA7}, {"currency", 0xA4}, {"quotedblleft", 0x201C}, {"guillemotleft", 0xAB}, {"guilsinglleft", 0x2039}, {"guilsinglright", 0x203A},
  {"fi", 0xFB01}, {"fl", 0xFB02}, {"ff", 0xFB00}, {"ffi", 0xFB03}, {"ffl", 0xFB04}, {"endash", 0x2013}, {"dagger", 0x2020}, {"daggerdbl", 0x2021},
  {"periodcentered", 0xB7}, {"middot", 0xB7}, {"paragraph", 0xB6}, {"bullet", 0x2022}, {"quotesinglbase", 0x201A}, {"quotedblbase", 0x201E},
  {"quotedblright", 0x201D}, {"guillemotright", 0xBB}, {"ellipsis", 0x2026}, {"perthousand", 0x2030}, {"questiondown", 0xBF}, {"acute", 0xB4},
  {"circumflex", 0x2C6}, {"tilde", 0x2DC}, {"macron", 0xAF}, {"breve", 0x2D8}, {"dotaccent", 0x2D9}, {"dieresis", 0xA8}, {"ring", 0x2DA},
  {"cedilla", 0xB8}, {"hungarumlaut", 0x2DD}, {"ogonek", 0x2DB}, {"caron", 0x2C7}, {"emdash", 0x2014}, {"AE", 0xC6}, {"ordfeminine", 0xAA},
  {"Lslash", 0x141}, {"Oslash", 0xD8}, {"OE", 0x152}, {"ordmasculine", 0xBA}, {"ae", 0xE6}, {"dotlessi", 0x131}, {"lslash", 0x142},
  {"oslash", 0xF8}, {"oe", 0x153}, {"germandbls", 0xDF}, {"nbspace", 0xA0}, {"nonbreakingspace", 0xA0}, {"brokenbar", 0xA6}, {"copyright", 0xA9},
  {"logicalnot", 0xAC}, {"registered", 0xAE}, {"degree", 0xB0}, {"plusminus", 0xB1}, {"twosuperior", 0xB2}, {"threesuperior", 0xB3},
  {"mu", 0xB5}, {"onesuperior", 0xB9}, {"onequarter", 0xBC}, {"onehalf", 0xBD}, {"threequarters", 0xBE}, {"Agrave", 0xC0}, {"Aacute", 0xC1},
  {"Acircumflex", 0xC2}, {"Atilde", 0xC3}, {"Adieresis", 0xC4}, {"Aring", 0xC5}, {"Ccedilla", 0xC7}, {"Egrave", 0xC8}, {"Eacute", 0xC9},
  {"Ecircumflex", 0xCA}, {"Edieresis", 0xCB}, {"Igrave", 0xCC}, {"Iacute", 0xCD}, {"Icircumflex", 0xCE}, {"Idieresis", 0xCF}, {"Eth", 0xD0},
  {"Ntilde", 0xD1}, {"Ograve", 0xD2}, {"Oacute", 0xD3}, {"Ocircumflex", 0xD4}, {"Otilde", 0xD5}, {"Odieresis", 0xD6}, {"multiply", 0xD7},
  {"Ugrave", 0xD9}, {"Uacute", 0xDA}, {"Ucircumflex", 0xDB}, {"Udieresis", 0xDC}, {"Yacute", 0xDD}, {"Thorn", 0xDE}, {"agrave", 0xE0},
  {"aacute", 0xE1}, {"acircumflex", 0xE2}, {"atilde", 0xE3}, {"adieresis", 0xE4}, {"aring", 0xE5}, {"ccedilla", 0xE7}, {"egrave", 0xE8},
  {"eacute", 0xE9}, {"ecircumflex", 0xEA}, {"edieresis", 0xEB}, {"igrave", 0xEC}, {"iacute", 0xED}, {"icircumflex", 0xEE}, {"idieresis", 0xEF},
  {"eth", 0xF0}, {"ntilde", 0xF1}, {"ograve", 0xF2}, {"oacute", 0xF3}, {"ocircumflex", 0xF4}, {"otilde", 0xF5}, {"odieresis", 0xF6},
  {"divide", 0xF7}, {"ugrave", 0xF9}, {"uacute", 0xFA}, {"ucircumflex", 0xFB}, {"udieresis", 0xFC}, {"yacute", 0xFD}, {"thorn", 0xFE},
  {"ydieresis", 0xFF}, {"Euro", 0x20AC}, {"Scaron", 0x160}, {"scaron", 0x161}, {"Zcaron", 0x17D}, {"zcaron", 0x17E}, {"Ydieresis", 0x178},
  {"trademark", 0x2122}, {"minus", 0x2212}, {"dotlessj", 0x237}, {"sfthyphen", 0xAD}, {"softhyphen", 0xAD}, {"Delta", 0x2206}, {"Omega", 0x2126},
  {"pi", 0x3C0}, {"approxequal", 0x2248}, {"notequal", 0x2260}, {"lessequal", 0x2264}, {"greaterequal", 0x2265}, {"infinity", 0x221E},
  {"partialdiff", 0x2202}, {"summation", 0x2211}, {"product", 0x220F}, {"integral", 0x222B}, {"radical", 0x221A}, {"lozenge", 0x25CA},
  {"arrowleft", 0x2190}, {"arrowup", 0x2191}, {"arrowright", 0x2192}, {"arrowdown", 0x2193}, {"checkmark", 0x2713}, {"dieresistonos", 0x385},
  {"alpha", 0x3B1}, {"beta", 0x3B2}, {"gamma", 0x3B3}, {"delta", 0x3B4}, {"epsilon", 0x3B5}, {"theta", 0x3B8}, {"lambda", 0x3BB}, {"sigma", 0x3C3},
  {"tau", 0x3C4}, {"phi", 0x3C6}, {"omega", 0x3C9}, {"Gamma", 0x393}, {"Theta", 0x398}, {"Lambda", 0x39B}, {"Sigma", 0x3A3}, {"Phi", 0x3A6},
  {"Psi", 0x3A8}, {"Abreve", 0x102}, {"abreve", 0x103}, {"Cacute", 0x106}, {"cacute", 0x107}, {"Ccaron", 0x10C}, {"ccaron", 0x10D},
  {"Ecaron", 0x11A}, {"ecaron", 0x11B}, {"Eogonek", 0x118}, {"eogonek", 0x119}, {"Nacute", 0x143}, {"nacute", 0x144}, {"Ncaron", 0x147},
  {"ncaron", 0x148}, {"Rcaron", 0x158}, {"rcaron", 0x159}, {"Sacute", 0x15A}, {"sacute", 0x15B}, {"Tcaron", 0x164}, {"tcaron", 0x165},
  {"Uring", 0x16E}, {"uring", 0x16F}, {"Zacute", 0x179}, {"zacute", 0x17A}, {"Zdotaccent", 0x17B}, {"zdotaccent", 0x17C}, {"Aogonek", 0x104},
  {"aogonek", 0x105}, {"Idotaccent", 0x130}, {"Gbreve", 0x11E}, {"gbreve", 0x11F}, {"Scedilla", 0x15E}, {"scedilla", 0x15F},
  {"Ohungarumlaut", 0x150}, {"ohungarumlaut", 0x151}, {"Uhungarumlaut", 0x170}, {"uhungarumlaut", 0x171}, {"Dcroat", 0x110}, {"dcroat", 0x111},
  {"commaaccent", 0xF6C3}, {"estimated", 0x212E}, {"afii61352", 0x2116}, {"afii00208", 0x2015}, {"figuredash", 0x2012}, {"quoteleftreversed", 0x201B},
};

// WinAnsiEncoding 0x80..0x9F
const uint16_t kWinHigh[32] = {0x20AC, 0x2022, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x2022, 0x017D, 0x2022,
                               0x2022, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x2022, 0x017E, 0x0178};
// MacRomanEncoding 0x80..0xFF
const wchar_t* kMacHigh =
    L"\u00C4\u00C5\u00C7\u00C9\u00D1\u00D6\u00DC\u00E1\u00E0\u00E2\u00E4\u00E3\u00E5\u00E7\u00E9\u00E8"
    L"\u00EA\u00EB\u00ED\u00EC\u00EE\u00EF\u00F1\u00F3\u00F2\u00F4\u00F6\u00F5\u00FA\u00F9\u00FB\u00FC"
    L"\u2020\u00B0\u00A2\u00A3\u00A7\u2022\u00B6\u00DF\u00AE\u00A9\u2122\u00B4\u00A8\u2260\u00C6\u00D8"
    L"\u221E\u00B1\u2264\u2265\u00A5\u00B5\u2202\u2211\u220F\u03C0\u222B\u00AA\u00BA\u03A9\u00E6\u00F8"
    L"\u00BF\u00A1\u00AC\u221A\u0192\u2248\u2206\u00AB\u00BB\u2026\u00A0\u00C0\u00C3\u00D5\u0152\u0153"
    L"\u2013\u2014\u201C\u201D\u2018\u2019\u00F7\u25CA\u00FF\u0178\u2044\u20AC\u2039\u203A\uFB01\uFB02"
    L"\u2021\u00B7\u201A\u201E\u2030\u00C2\u00CA\u00C1\u00CB\u00C8\u00CD\u00CE\u00CF\u00CC\u00D3\u00D4"
    L"\uF8FF\u00D2\u00DA\u00DB\u00D9\u0131\u02C6\u02DC\u00AF\u02D8\u02D9\u02DA\u00B8\u02DD\u02DB\u02C7";
// StandardEncoding codes above 0x7E
const std::pair<uint8_t, uint16_t> kStdHigh[] = {
  {0xA1, 0xA1}, {0xA2, 0xA2}, {0xA3, 0xA3}, {0xA4, 0x2044}, {0xA5, 0xA5}, {0xA6, 0x192}, {0xA7, 0xA7}, {0xA8, 0xA4}, {0xA9, 0x27}, {0xAA, 0x201C},
  {0xAB, 0xAB}, {0xAC, 0x2039}, {0xAD, 0x203A}, {0xAE, 0xFB01}, {0xAF, 0xFB02}, {0xB1, 0x2013}, {0xB2, 0x2020}, {0xB3, 0x2021}, {0xB4, 0xB7},
  {0xB6, 0xB6}, {0xB7, 0x2022}, {0xB8, 0x201A}, {0xB9, 0x201E}, {0xBA, 0x201D}, {0xBB, 0xBB}, {0xBC, 0x2026}, {0xBD, 0x2030}, {0xBF, 0xBF},
  {0xC1, 0x60}, {0xC2, 0xB4}, {0xC3, 0x2C6}, {0xC4, 0x2DC}, {0xC5, 0xAF}, {0xC6, 0x2D8}, {0xC7, 0x2D9}, {0xC8, 0xA8}, {0xCA, 0x2DA},
  {0xCB, 0xB8}, {0xCD, 0x2DD}, {0xCE, 0x2DB}, {0xCF, 0x2C7}, {0xD0, 0x2014}, {0xE1, 0xC6}, {0xE3, 0xAA}, {0xE8, 0x141}, {0xE9, 0xD8},
  {0xEA, 0x152}, {0xEB, 0xBA}, {0xF1, 0xE6}, {0xF5, 0x131}, {0xF8, 0x142}, {0xF9, 0xF8}, {0xFA, 0x153}, {0xFB, 0xDF}};

enum Enc { E_STD, E_WIN, E_MAC };
void BaseEncoding(Enc e, wchar_t out[256]) {
  for (int i = 0; i < 256; i++) out[i] = 0;
  for (int i = 0x20; i < 0x7F; i++) out[i] = (wchar_t)i;
  if (e == E_STD) {
    out[0x27] = 0x2019;
    out[0x60] = 0x2018;
    for (auto& p : kStdHigh) out[p.first] = p.second;
  } else if (e == E_WIN) {
    for (int i = 0; i < 32; i++) out[0x80 + i] = kWinHigh[i];
    for (int i = 0xA0; i < 0x100; i++) out[i] = (wchar_t)i;
    out[0xAD] = 0x2D;
  } else {
    for (int i = 0; i < 128; i++) out[0x80 + i] = kMacHigh[i];
  }
}

// Standard 14 font widths for 0x20..0x7E (1/1000 em).
const uint16_t kHelv[95] = {278, 278, 355, 556, 556, 889, 667, 191, 333, 333, 389, 584, 278, 333, 278, 278, 556, 556, 556, 556, 556, 556, 556, 556,
                            556, 556, 278, 278, 584, 584, 584, 556, 1015, 667, 667, 722, 722, 667, 611, 778, 722, 278, 500, 667, 556, 833, 722, 778,
                            667, 778, 722, 667, 611, 722, 667, 944, 667, 667, 611, 278, 278, 278, 469, 556, 333, 556, 556, 500, 556, 556, 278, 556,
                            556, 222, 222, 500, 222, 833, 556, 556, 556, 556, 333, 500, 278, 556, 500, 722, 500, 500, 500, 334, 260, 334, 584};
const uint16_t kHelvB[95] = {278, 333, 474, 556, 556, 889, 722, 238, 333, 333, 389, 584, 278, 333, 278, 278, 556, 556, 556, 556, 556, 556, 556, 556,
                             556, 556, 333, 333, 584, 584, 584, 611, 975, 722, 722, 722, 722, 667, 611, 778, 722, 278, 556, 722, 611, 833, 722, 778,
                             667, 778, 722, 667, 611, 722, 667, 944, 667, 667, 611, 333, 278, 333, 584, 556, 333, 556, 611, 556, 611, 556, 333, 611,
                             611, 278, 278, 556, 278, 889, 611, 611, 611, 611, 389, 556, 333, 611, 556, 778, 556, 556, 500, 389, 280, 389, 584};
const uint16_t kTimes[95] = {250, 333, 408, 500, 500, 833, 778, 180, 333, 333, 500, 564, 250, 333, 250, 278, 500, 500, 500, 500, 500, 500, 500, 500,
                             500, 500, 278, 278, 564, 564, 564, 444, 921, 722, 667, 667, 722, 611, 556, 722, 722, 333, 389, 722, 611, 889, 722, 722,
                             556, 722, 667, 556, 611, 722, 722, 944, 722, 722, 611, 333, 278, 333, 469, 500, 333, 444, 500, 444, 500, 444, 333, 500,
                             500, 278, 278, 500, 278, 778, 500, 500, 500, 500, 333, 389, 278, 500, 500, 722, 500, 500, 444, 480, 200, 480, 541};

std::string StripSubset(const std::string& n) {
  if (n.size() > 7 && n[6] == '+') {
    bool tag = true;
    for (int i = 0; i < 6; i++) if (n[i] < 'A' || n[i] > 'Z') tag = false;
    if (tag) return n.substr(7);
  }
  return n;
}

// ---------------------------------------------------------------- fonts

struct Range { int len; uint32_t lo, hi; };

struct FontInfo {
  bool type0 = false, type3 = false, vertical = false;
  std::vector<Range> codespace;         // composite fonts
  std::map<uint32_t, std::wstring> toUni;
  wchar_t enc[256] = {};                 // simple fonts
  bool encSet[256] = {};
  double w[256] = {};                   // simple widths in text space units
  bool wSet[256] = {};
  double missing = 0.5;
  std::map<uint32_t, double> cidW;      // composite widths (text space units)
  double dw = 1.0;
  bool identity = true;                 // code == CID
  std::map<uint32_t, uint32_t> cidMap;  // embedded CMap code -> CID
  std::vector<std::pair<Range, uint32_t>> cidRanges;
  bool ucs2 = false;                    // code is UCS-2/UTF-16 (Uni*-UCS2/UTF16 CMaps)
  unsigned codepage = 0;                // legacy CJK CMaps
  double ascent = 0.8, descent = -0.2;
  double fm = 0.001;                    // glyph space -> text space (Type3: FontMatrix[0])
  std::string base;
  bool bold = false, italic = false, serif = false, mono = false;
};

std::wstring Utf16Be(const std::string& s) {
  std::wstring o;
  if (s.size() == 1) { o += (wchar_t)(uint8_t)s[0]; return o; }
  for (size_t i = 0; i + 1 < s.size(); i += 2) o += (wchar_t)(((uint8_t)s[i] << 8) | (uint8_t)s[i + 1]);
  return o;
}

uint32_t CodeOf(const std::string& s) {
  uint32_t v = 0;
  for (unsigned char c : s) v = (v << 8) | c;
  return v;
}

double NumOf(Document& d, const P& o, double def = 0) {
  P v = d.Resolve(o);
  return v && v->t == T::Num ? v->n : def;
}

void ParseCMap(Document& doc, const P& stream, FontInfo& f, bool toUnicode, int depth = 0) {
  std::string data;
  if (!stream || stream->t != T::Stream || depth > 4 || !doc.Decode(stream, data)) return;
  ParseContent(data, [&](const std::string& op, std::vector<P>& a) {
    if (op == "endcodespacerange") {
      if (toUnicode && !f.codespace.empty()) return;
      for (size_t i = 0; i + 1 < a.size(); i += 2)
        if (a[i]->t == T::Str && a[i + 1]->t == T::Str && !a[i]->s.empty() && a[i]->s.size() <= 4)
          f.codespace.push_back({(int)a[i]->s.size(), CodeOf(a[i]->s), CodeOf(a[i + 1]->s)});
    } else if (op == "endbfchar" && toUnicode) {
      for (size_t i = 0; i + 1 < a.size(); i += 2) {
        if (a[i]->t != T::Str) continue;
        if (a[i + 1]->t == T::Str) f.toUni[CodeOf(a[i]->s)] = Utf16Be(a[i + 1]->s);
        else if (a[i + 1]->t == T::Name) f.toUni[CodeOf(a[i]->s)] = GlyphNameToUnicode(a[i + 1]->s);
      }
    } else if (op == "endbfrange" && toUnicode) {
      for (size_t i = 0; i + 2 < a.size(); i += 3) {
        if (a[i]->t != T::Str || a[i + 1]->t != T::Str) continue;
        uint32_t lo = CodeOf(a[i]->s), hi = CodeOf(a[i + 1]->s);
        if (hi < lo || hi - lo > 65536) continue;
        if (a[i + 2]->t == T::Str) {
          std::wstring base = Utf16Be(a[i + 2]->s);
          if (base.empty()) continue;
          for (uint32_t c = lo; c <= hi; c++) {
            std::wstring u = base;
            u.back() = (wchar_t)(u.back() + (c - lo));
            f.toUni[c] = u;
          }
        } else if (a[i + 2]->t == T::Array) {
          for (uint32_t c = lo; c <= hi && c - lo < a[i + 2]->a.size(); c++) {
            P d = a[i + 2]->a[c - lo];
            if (d && d->t == T::Str) f.toUni[c] = Utf16Be(d->s);
          }
        }
      }
    } else if (op == "endcidrange" && !toUnicode) {
      for (size_t i = 0; i + 2 < a.size(); i += 3)
        if (a[i]->t == T::Str && a[i + 1]->t == T::Str && a[i + 2]->t == T::Num)
          f.cidRanges.push_back({{(int)a[i]->s.size(), CodeOf(a[i]->s), CodeOf(a[i + 1]->s)}, (uint32_t)a[i + 2]->n});
      f.identity = false;
    } else if (op == "endcidchar" && !toUnicode) {
      for (size_t i = 0; i + 1 < a.size(); i += 2)
        if (a[i]->t == T::Str && a[i + 1]->t == T::Num) f.cidMap[CodeOf(a[i]->s)] = (uint32_t)a[i + 1]->n;
      f.identity = false;
    } else if (op == "usecmap" && !a.empty() && a[0]->t == T::Name && !toUnicode) {
      if (a[0]->s.find("Identity") == std::string::npos) f.identity = false;
    }
  });
}

void PredefinedCMap(const std::string& name, FontInfo& f) {
  f.vertical = name.size() > 2 && name.substr(name.size() - 2) == "-V";
  if (name == "Identity-H" || name == "Identity-V") { f.codespace = {{2, 0, 0xFFFF}}; return; }
  f.identity = false;
  if (name.find("UCS2") != std::string::npos || name.find("UTF16") != std::string::npos) {
    f.ucs2 = true;
    f.codespace = {{2, 0, 0xFFFF}};
    return;
  }
  if (name.find("GB") != std::string::npos) f.codepage = 936;
  else if (name.find("B5") != std::string::npos || name.find("ETen") != std::string::npos || name.find("HKscs") != std::string::npos || name.find("CNS") != std::string::npos) f.codepage = 950;
  else if (name.find("RKSJ") != std::string::npos || name.find("EUC") != std::string::npos || name.find("90") != std::string::npos) f.codepage = name.find("EUC") != std::string::npos && name.find("GB") == std::string::npos && name.find("KSC") == std::string::npos ? 20932 : 932;
  if (name.find("KSC") != std::string::npos || name.find("UHC") != std::string::npos) f.codepage = 949;
  if (name.find("GB") != std::string::npos) f.codepage = 936;
  f.codespace = {{1, 0, 0x80}, {2, 0x8100, 0xFEFF}};
}

void ReadDescriptor(Document& doc, const P& fd0, FontInfo& f) {
  P fd = doc.Resolve(fd0);
  if (!fd || !fd->IsDict()) return;
  double a = NumOf(doc, fd->Get("Ascent")), d = NumOf(doc, fd->Get("Descent"));
  if (a > 100 && a < 2000) f.ascent = a / 1000;
  if (d < 0 && d > -1000) f.descent = d / 1000;
  int flags = (int)NumOf(doc, fd->Get("Flags"));
  if (flags & 64) f.italic = true;
  if (flags & 262144) f.bold = true;
  if (flags & 2) f.serif = true;
  if (flags & 1) f.mono = true;
  if (NumOf(doc, fd->Get("FontWeight")) >= 600) f.bold = true;
  if (NumOf(doc, fd->Get("ItalicAngle")) < -3) f.italic = true;
  double mw = NumOf(doc, fd->Get("MissingWidth"), -1);
  if (mw > 0) f.missing = mw / 1000;
}

void NameStyle(FontInfo& f) {
  std::string n = f.base;
  for (auto& c : n) c = (char)tolower((unsigned char)c);
  if (n.find("bold") != std::string::npos || n.find("black") != std::string::npos || n.find("heavy") != std::string::npos || n.find("semibold") != std::string::npos || n.find("demi") != std::string::npos) f.bold = true;
  if (n.find("italic") != std::string::npos || n.find("oblique") != std::string::npos) f.italic = true;
  if (n.find("times") != std::string::npos || n.find("serif") != std::string::npos || n.find("song") != std::string::npos || n.find("georgia") != std::string::npos || n.find("garamond") != std::string::npos || n.find("cambria") != std::string::npos || n.find("mincho") != std::string::npos)
    if (n.find("sans") == std::string::npos) f.serif = true;
  if (n.find("courier") != std::string::npos || n.find("mono") != std::string::npos || n.find("consol") != std::string::npos) f.mono = true;
}

std::unique_ptr<FontInfo> LoadFont(Document& doc, const P& fontDict) {
  auto f = std::make_unique<FontInfo>();
  P fd = doc.Resolve(fontDict);
  if (!fd || !fd->IsDict()) { BaseEncoding(E_STD, f->enc); for (int i = 0; i < 256; i++) f->encSet[i] = f->enc[i] != 0; return f; }
  P sub = doc.Resolve(fd->Get("Subtype"));
  std::string st = sub && sub->t == T::Name ? sub->s : "";
  P bf = doc.Resolve(fd->Get("BaseFont"));
  f->base = StripSubset(bf && bf->t == T::Name ? bf->s : "");
  P tu = doc.Resolve(fd->Get("ToUnicode"));
  if (st == "Type0") {
    f->type0 = true;
    P enc = doc.Resolve(fd->Get("Encoding"));
    if (enc && enc->t == T::Name) PredefinedCMap(enc->s, *f);
    else if (enc && enc->t == T::Stream) {
      P un = doc.Resolve(enc->Get("UseCMap"));
      if (un && un->t == T::Name) PredefinedCMap(un->s, *f);
      ParseCMap(doc, enc, *f, false);
      P cmn = doc.Resolve(enc->Get("CMapName"));
      if (cmn && cmn->t == T::Name && cmn->s.find("-V") != std::string::npos) f->vertical = true;
    } else f->codespace = {{2, 0, 0xFFFF}};
    if (f->codespace.empty()) f->codespace = {{2, 0, 0xFFFF}};
    P df = doc.Resolve(fd->Get("DescendantFonts"));
    P cid = df && df->t == T::Array && !df->a.empty() ? doc.Resolve(df->a[0]) : nullptr;
    if (cid && cid->IsDict()) {
      ReadDescriptor(doc, cid->Get("FontDescriptor"), *f);
      double dw = NumOf(doc, cid->Get("DW"), 1000);
      f->dw = dw / 1000;
      P W = doc.Resolve(cid->Get("W"));
      if (W && W->t == T::Array) {
        for (size_t i = 0; i < W->a.size();) {
          P a = doc.Resolve(W->a[i]);
          if (!a || a->t != T::Num) { i++; continue; }
          uint32_t c0 = (uint32_t)a->n;
          P b = i + 1 < W->a.size() ? doc.Resolve(W->a[i + 1]) : nullptr;
          if (b && b->t == T::Array) {
            for (size_t k = 0; k < b->a.size() && k < 65536; k++) f->cidW[c0 + (uint32_t)k] = NumOf(doc, b->a[k], dw) / 1000;
            i += 2;
          } else if (b && b->t == T::Num && i + 2 < W->a.size()) {
            uint32_t c1 = (uint32_t)b->n;
            double wv = NumOf(doc, W->a[i + 2], dw) / 1000;
            for (uint32_t c = c0; c <= c1 && c - c0 < 65536; c++) f->cidW[c] = wv;
            i += 3;
          } else i++;
        }
      }
      P csi = doc.Resolve(cid->Get("CIDSystemInfo"));
      if (csi && csi->IsDict() && !tu && !f->ucs2 && !f->codepage) {
        // without ToUnicode the CID cannot be mapped (no CID->Unicode tables are bundled)
      }
    }
  } else {
    f->type3 = st == "Type3";
    if (f->type3) {
      P fm = doc.Resolve(fd->Get("FontMatrix"));
      if (fm && fm->t == T::Array && fm->a.size() >= 4) f->fm = NumOf(doc, fm->a[0], 0.001);
    }
    ReadDescriptor(doc, fd->Get("FontDescriptor"), *f);
    P fdesc = doc.Resolve(fd->Get("FontDescriptor"));
    int flags = fdesc && fdesc->IsDict() ? (int)NumOf(doc, fdesc->Get("Flags")) : 0;
    bool symbolic = (flags & 4) && !(flags & 32);
    P enc = doc.Resolve(fd->Get("Encoding"));
    Enc base = st == "TrueType" ? E_WIN : E_STD;
    auto encName = [&](const std::string& n) {
      if (n == "WinAnsiEncoding") base = E_WIN;
      else if (n == "MacRomanEncoding") base = E_MAC;
      else if (n == "StandardEncoding") base = E_STD;
    };
    if (enc && enc->t == T::Name) encName(enc->s);
    else if (enc && enc->IsDict()) { P be = doc.Resolve(enc->Get("BaseEncoding")); if (be && be->t == T::Name) encName(be->s); }
    BaseEncoding(base, f->enc);
    if (symbolic && !(enc && enc->t == T::Name)) for (int i = 0; i < 256; i++) if (!f->enc[i] && i >= 0x20) f->enc[i] = (wchar_t)i;
    if (enc && enc->IsDict()) {
      P diff = doc.Resolve(enc->Get("Differences"));
      if (diff && diff->t == T::Array) {
        int code = 0;
        for (auto& x : diff->a) {
          P v = doc.Resolve(x);
          if (!v) continue;
          if (v->t == T::Num) code = (int)v->n;
          else if (v->t == T::Name && code >= 0 && code < 256) {
            std::wstring u = GlyphNameToUnicode(v->s);
            f->enc[code] = u.empty() ? 0 : u[0];
            code++;
          }
        }
      }
    }
    for (int i = 0; i < 256; i++) f->encSet[i] = f->enc[i] != 0;
    int first = (int)NumOf(doc, fd->Get("FirstChar"), 0);
    P W = doc.Resolve(fd->Get("Widths"));
    if (W && W->t == T::Array) {
      for (size_t i = 0; i < W->a.size(); i++) {
        int c = first + (int)i;
        if (c < 0 || c > 255) continue;
        f->w[c] = NumOf(doc, W->a[i]) * f->fm;
        f->wSet[c] = true;
      }
    } else {
      for (int c = 0; c < 256; c++) {
        wchar_t u = f->enc[c];
        if (u) { f->w[c] = StdFontWidth(f->base, u) / 1000.0; f->wSet[c] = true; }
      }
    }
  }
  if (tu && tu->t == T::Stream) ParseCMap(doc, tu, *f, true);
  NameStyle(*f);
  return f;
}

// ---------------------------------------------------------------- interpreter

struct M6 {
  double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;
  M6 operator*(const M6& o) const {  // this then o
    return {a * o.a + b * o.c, a * o.b + b * o.d, c * o.a + d * o.c, c * o.b + d * o.d, e * o.a + f * o.c + o.e, e * o.b + f * o.d + o.f};
  }
  void Apply(double x, double y, double& X, double& Y) const { X = a * x + c * y + e; Y = b * x + d * y + f; }
};

struct GS {
  M6 ctm;
  double tc = 0, tw = 0, th = 1, tl = 0, trise = 0, tfs = 0;
  FontInfo* font = nullptr;
  uint32_t fill = 0;
  int fillComps = 1;
};

struct Extractor {
  Document& doc;
  PageText& out;
  M6 toDisplay;
  std::map<const Obj*, std::unique_ptr<FontInfo>> fonts;
  std::vector<GS> stack;
  GS gs;
  M6 tm, tlm;
  int depth = 0;
  bool newBlock = true;
  size_t limit = 400000;
  int curOp = -1;
  std::vector<size_t> partStart;  // page content: start offsets of the /Contents parts

  Extractor(Document& d, PageText& o) : doc(d), out(o) {}

  FontInfo* Font(const P& res, const std::string& name) {
    P r = doc.Resolve(res);
    P fontsD = r && r->IsDict() ? doc.Resolve(r->Get("Font")) : nullptr;
    P fd = fontsD && fontsD->IsDict() ? doc.Resolve(fontsD->Get(name)) : nullptr;
    const Obj* key = fd.get();
    auto it = fonts.find(key);
    if (it != fonts.end()) return it->second.get();
    auto f = LoadFont(doc, fd);
    FontInfo* p = f.get();
    fonts[key] = std::move(f);
    return p;
  }

  static uint32_t Rgb(double r, double g, double b) {
    auto c = [](double v) { return (uint32_t)std::lround(std::clamp(v, 0.0, 1.0) * 255); };
    return (c(r) << 16) | (c(g) << 8) | c(b);
  }
  void SetFill(const std::vector<P>& a, int comps) {
    std::vector<double> v;
    for (auto& x : a) if (x && x->t == T::Num) v.push_back(x->n);
    if (comps == 0) comps = (int)v.size();
    if (comps == 1 && v.size() >= 1) gs.fill = Rgb(v[0], v[0], v[0]);
    else if (comps == 3 && v.size() >= 3) gs.fill = Rgb(v[0], v[1], v[2]);
    else if (comps == 4 && v.size() >= 4) gs.fill = Rgb((1 - v[0]) * (1 - v[3]), (1 - v[1]) * (1 - v[3]), (1 - v[2]) * (1 - v[3]));
  }

  void ShowString(const std::string& s) {
    FontInfo* f = gs.font;
    if (!f) return;
    size_t i = 0;
    while (i < s.size()) {
      if (out.glyphs.size() >= limit) return;
      uint32_t code;
      int n = 1;
      std::string bytes;
      if (f->type0) {
        n = 0;
        for (int len = 1; len <= 4 && !n; len++) {
          if (i + len > s.size()) break;
          uint32_t c = CodeOf(s.substr(i, len));
          for (auto& r : f->codespace) if (r.len == len && c >= r.lo && c <= r.hi) { n = len; break; }
        }
        if (!n) n = (int)std::min<size_t>(f->codespace.empty() ? 2 : f->codespace[0].len, s.size() - i);
      }
      bytes = s.substr(i, n);
      code = CodeOf(bytes);
      i += n;
      std::wstring u;
      auto tuIt = f->toUni.find(code);
      if (tuIt != f->toUni.end()) u = tuIt->second;
      else if (!f->type0) { if (f->encSet[code & 0xFF]) u = std::wstring(1, f->enc[code & 0xFF]); }
      else if (f->ucs2) u = std::wstring(1, (wchar_t)code);
#ifdef _WIN32
      else if (f->codepage) {
        wchar_t buf[4];
        int k = MultiByteToWideChar(f->codepage, 0, bytes.data(), (int)bytes.size(), buf, 4);
        if (k > 0) u.assign(buf, k);
      }
#endif
      // width
      double w0;
      if (f->type0) {
        uint32_t cid = code;
        if (!f->identity) {
          auto m = f->cidMap.find(code);
          if (m != f->cidMap.end()) cid = m->second;
          else for (auto& r : f->cidRanges) if (r.first.len == n && code >= r.first.lo && code <= r.first.hi) { cid = r.second + (code - r.first.lo); break; }
        }
        auto it = f->cidW.find(cid);
        w0 = it != f->cidW.end() ? it->second : f->dw;
      } else {
        int c = code & 0xFF;
        w0 = f->wSet[c] ? f->w[c] : f->missing;
      }
      bool isSpace = n == 1 && code == 32;
      M6 trm = M6{gs.tfs * gs.th, 0, 0, gs.tfs, 0, gs.trise} * tm * gs.ctm * toDisplay;
      double adv = f->vertical ? 0 : w0;
      double gx0 = 0, gx1 = adv > 0.01 ? adv : (f->vertical ? 1 : 0.5 * std::max(0.0, w0));
      double ya = f->ascent, yd = f->descent;
      if (f->type3) { ya = 0.8; yd = -0.2; }
      if (f->vertical) { gx0 = -0.5; gx1 = 0.5; ya = 0; yd = -1; }
      double X[4], Y[4];
      const double cornerX[4] = {gx0, gx1, gx0, gx1}, cornerY[4] = {yd, yd, ya, ya};
      for (int k = 0; k < 4; k++) trm.Apply(cornerX[k], cornerY[k], X[k], Y[k]);
      TextGlyph g;
      g.u = u;
      g.x0 = (float)std::min({X[0], X[1], X[2], X[3]});
      g.x1 = (float)std::max({X[0], X[1], X[2], X[3]});
      g.y0 = (float)std::min({Y[0], Y[1], Y[2], Y[3]});
      g.y1 = (float)std::max({Y[0], Y[1], Y[2], Y[3]});
      g.size = (float)std::hypot(trm.c, trm.d);
      double bx, by;
      trm.Apply(0, 0, bx, by);
      g.baseline = (float)by;
      g.horizontal = !f->vertical && std::fabs(trm.b) < 0.1 * std::fabs(trm.a) + 1e-9 && trm.a > 0;
      g.space = isSpace || (u.size() == 1 && (u[0] == L' ' || u[0] == 0xA0 || u[0] == 0x3000));
      bool keep = !(g.space && u.empty());
      g.op = curOp;
      if (keep && g.size > 0.1f) AddGlyph(g, f, (float)(gx1 - gx0) * g.size);
      // advance
      double tx, ty = 0;
      if (f->vertical) { tx = 0; ty = -1.0 * gs.tfs + gs.tc + (isSpace ? gs.tw : 0); tm = M6{1, 0, 0, 1, 0, ty} * tm; }
      else {
        tx = (w0 * gs.tfs + gs.tc + (isSpace ? gs.tw : 0)) * gs.th;
        tm = M6{1, 0, 0, 1, tx, 0} * tm;
      }
      if (curOp >= 0) {
        TextOp& o = out.ops[curOp];
        if (std::fabs(gs.tfs) < 1e-9 || std::fabs(gs.th) < 1e-9) o.ok = false;
        else o.tj += f->vertical ? -ty * 1000 / gs.tfs : -tx * 1000 / (gs.tfs * gs.th);
      }
    }
  }

  void AddGlyph(TextGlyph& g, FontInfo* f, float /*width*/) {
    int gi = (int)out.glyphs.size();
    TextRun* r = out.runs.empty() ? nullptr : &out.runs.back();
    bool sameOp = r && g.op >= 0 && !out.glyphs.empty() && out.glyphs.back().op == g.op;
    bool cont = sameOp || (r && !newBlock && r->font == f->base && std::fabs(r->size - g.size) < 0.05f * g.size + 0.01f && r->horizontal == g.horizontal &&
                g.horizontal && std::fabs(r->baseline - g.baseline) < 0.2f * g.size && g.x0 > r->x1 - 0.5f * g.size && g.x0 < r->x1 + 1.2f * g.size &&
                r->color == gs.fill);
    if (!cont) {
      TextRun nr;
      nr.font = f->base;
      nr.bold = f->bold;
      nr.italic = f->italic;
      nr.serif = f->serif;
      nr.mono = f->mono;
      nr.size = g.size;
      nr.color = gs.fill;
      nr.x0 = g.x0; nr.y0 = g.y0; nr.x1 = g.x1; nr.y1 = g.y1;
      nr.baseline = g.baseline;
      nr.first = gi;
      nr.horizontal = g.horizontal;
      out.runs.push_back(nr);
      r = &out.runs.back();
    }
    newBlock = false;
    r->x0 = std::min(r->x0, g.x0); r->y0 = std::min(r->y0, g.y0);
    r->x1 = std::max(r->x1, g.x1); r->y1 = std::max(r->y1, g.y1);
    r->count = gi - r->first + 1;
    g.run = (int)out.runs.size() - 1;
    out.glyphs.push_back(g);
  }

  void Run(const std::string& content, const P& res) {
    if (depth > 8) return;
    depth++;
    ParseContentEx(content, [&](const std::string& op, std::vector<P>& a, size_t opStart, size_t opEnd) {
      auto n = [&](size_t i) { return i < a.size() && a[i] && a[i]->t == T::Num ? a[i]->n : 0.0; };
      curOp = -1;
      if (op == "Tj" || op == "TJ" || op == "'" || op == "\"") {
        TextOp o;
        o.kind = op == "Tj" ? 'j' : op == "TJ" ? 'J' : op[0];
        if (depth == 1) {
          for (size_t k = 0; k < partStart.size(); k++) {
            size_t ps = partStart[k], pe = k + 1 < partStart.size() ? partStart[k + 1] : content.size();
            if (opStart >= ps && opEnd <= pe) { o.part = (int)k; o.start = opStart - ps; o.end = opEnd - ps; break; }
          }
        }
        if (op == "\"") { o.aw = n(0); o.ac = n(1); }
        out.ops.push_back(o);
        curOp = (int)out.ops.size() - 1;
      }
      if (op == "q") { if (stack.size() < 64) stack.push_back(gs); }
      else if (op == "Q") { if (!stack.empty()) { gs = stack.back(); stack.pop_back(); } }
      else if (op == "cm" && a.size() >= 6) gs.ctm = M6{n(0), n(1), n(2), n(3), n(4), n(5)} * gs.ctm;
      else if (op == "BT") { tm = tlm = M6(); newBlock = true; }
      else if (op == "ET") { newBlock = true; }
      else if (op == "Tf" && a.size() >= 2) {
        gs.tfs = n(1);
        gs.font = a[0] && a[0]->t == T::Name ? Font(res, a[0]->s) : nullptr;
      }
      else if (op == "Tc") gs.tc = n(0);
      else if (op == "Tw") gs.tw = n(0);
      else if (op == "Tz") gs.th = n(0) / 100.0;
      else if (op == "TL") gs.tl = n(0);
      else if (op == "Ts") gs.trise = n(0);
      else if (op == "Td") { tlm = M6{1, 0, 0, 1, n(0), n(1)} * tlm; tm = tlm; }
      else if (op == "TD") { gs.tl = -n(1); tlm = M6{1, 0, 0, 1, n(0), n(1)} * tlm; tm = tlm; }
      else if (op == "Tm" && a.size() >= 6) { tlm = tm = M6{n(0), n(1), n(2), n(3), n(4), n(5)}; }
      else if (op == "T*") { tlm = M6{1, 0, 0, 1, 0, -gs.tl} * tlm; tm = tlm; }
      else if (op == "Tj") { if (!a.empty() && a[0]->t == T::Str) ShowString(a[0]->s); }
      else if (op == "'") { tlm = M6{1, 0, 0, 1, 0, -gs.tl} * tlm; tm = tlm; if (!a.empty() && a.back()->t == T::Str) ShowString(a.back()->s); }
      else if (op == "\"") {
        gs.tw = n(0); gs.tc = n(1);
        tlm = M6{1, 0, 0, 1, 0, -gs.tl} * tlm; tm = tlm;
        if (a.size() >= 3 && a[2]->t == T::Str) ShowString(a[2]->s);
      }
      else if (op == "TJ") {
        if (!a.empty() && a[0]->t == T::Array) {
          for (auto& x : a[0]->a) {
            if (!x) continue;
            if (x->t == T::Str) ShowString(x->s);
            else if (x->t == T::Num) {
              double adj = -x->n / 1000.0 * gs.tfs;
              if (gs.font && gs.font->vertical) tm = M6{1, 0, 0, 1, 0, adj} * tm;
              else tm = M6{1, 0, 0, 1, adj * gs.th, 0} * tm;
              if (curOp >= 0) out.ops[curOp].tj += x->n;
            }
          }
        }
      }
      else if (op == "g") SetFill(a, 1);
      else if (op == "rg") SetFill(a, 3);
      else if (op == "k") SetFill(a, 4);
      else if (op == "cs") {
        std::string cs = !a.empty() && a[0]->t == T::Name ? a[0]->s : "";
        gs.fillComps = cs == "DeviceRGB" || cs == "CalRGB" ? 3 : cs == "DeviceCMYK" ? 4 : cs == "DeviceGray" || cs == "CalGray" ? 1 : 0;
        if (gs.fillComps == 0) {
          P r = doc.Resolve(res);
          P csd = r && r->IsDict() ? doc.Resolve(r->Get("ColorSpace")) : nullptr;
          P c = csd && csd->IsDict() ? doc.Resolve(csd->Get(cs)) : nullptr;
          if (c && c->t == T::Array && c->a.size() >= 2) {
            P nm = doc.Resolve(c->a[0]);
            if (nm && nm->t == T::Name && nm->s == "ICCBased") { P icc = doc.Resolve(c->a[1]); gs.fillComps = icc && icc->IsDict() ? (int)NumOf(doc, icc->Get("N"), 0) : 0; }
            else if (nm && nm->t == T::Name && (nm->s == "CalRGB" || nm->s == "Lab")) gs.fillComps = 3;
            else if (nm && nm->t == T::Name && nm->s == "CalGray") gs.fillComps = 1;
          }
        }
        gs.fill = 0;
      }
      else if (op == "sc" || op == "scn") { if (gs.fillComps) SetFill(a, gs.fillComps); }
      else if (op == "Do" && !a.empty() && a[0]->t == T::Name) {
        P r = doc.Resolve(res);
        P xo = r && r->IsDict() ? doc.Resolve(r->Get("XObject")) : nullptr;
        P x = xo && xo->IsDict() ? doc.Resolve(xo->Get(a[0]->s)) : nullptr;
        P sub = x && x->t == T::Stream ? doc.Resolve(x->Get("Subtype")) : nullptr;
        if (sub && sub->t == T::Name && sub->s == "Form") {
          std::string data;
          if (doc.Decode(x, data)) {
            GS saved = gs;
            M6 savedTm = tm, savedTlm = tlm;
            P mx = doc.Resolve(x->Get("Matrix"));
            if (mx && mx->t == T::Array && mx->a.size() >= 6) {
              M6 m{NumOf(doc, mx->a[0], 1), NumOf(doc, mx->a[1]), NumOf(doc, mx->a[2]), NumOf(doc, mx->a[3], 1), NumOf(doc, mx->a[4]), NumOf(doc, mx->a[5])};
              gs.ctm = m * gs.ctm;
            }
            P xr = x->Get("Resources");
            size_t depthStack = stack.size();
            Run(data, xr ? xr : res);
            stack.resize(std::min(stack.size(), depthStack));
            gs = saved;
            tm = savedTm;
            tlm = savedTlm;
            newBlock = true;
          }
        }
      }
    });
    depth--;
  }
};

bool IsWsChar(wchar_t c) { return c == L' ' || c == L'\n' || c == L'\t' || c == L'\r' || c == 0xA0 || c == 0x3000; }
bool IsWordChar(wchar_t c) { return iswalnum(c) || c == L'_' || c > 0x2E80; }

}  // namespace

std::wstring GlyphNameToUnicode(const std::string& name0) {
  std::string name = name0;
  size_t dot = name.find('.');
  if (dot != std::string::npos && dot > 0) name = name.substr(0, dot);
  if (name.find('_') != std::string::npos) {
    std::wstring o;
    size_t p = 0;
    while (p <= name.size()) {
      size_t e = name.find('_', p);
      std::string part = name.substr(p, e == std::string::npos ? std::string::npos : e - p);
      o += GlyphNameToUnicode(part);
      if (e == std::string::npos) break;
      p = e + 1;
    }
    return o;
  }
  if (name.size() == 1 && isalpha((unsigned char)name[0])) return std::wstring(1, (wchar_t)name[0]);
  static std::map<std::string, uint16_t> table;
  if (table.empty()) for (auto& e : kNames) table[e.n] = e.u;
  auto it = table.find(name);
  if (it != table.end()) return std::wstring(1, (wchar_t)it->second);
  auto hex = [](const std::string& s, size_t from, size_t len, uint32_t& v) {
    v = 0;
    if (from + len > s.size()) return false;
    for (size_t i = from; i < from + len; i++) {
      char c = s[i];
      int d = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
      if (d < 0) return false;
      v = v * 16 + d;
    }
    return true;
  };
  uint32_t v;
  if (name.size() >= 7 && name.compare(0, 3, "uni") == 0 && (name.size() - 3) % 4 == 0) {
    std::wstring o;
    for (size_t p = 3; p + 4 <= name.size(); p += 4) { if (!hex(name, p, 4, v)) return L""; o += (wchar_t)v; }
    return o;
  }
  if (name.size() >= 5 && name.size() <= 7 && name[0] == 'u' && hex(name, 1, name.size() - 1, v)) {
    if (v >= 0x10000) { v -= 0x10000; return std::wstring{(wchar_t)(0xD800 + (v >> 10)), (wchar_t)(0xDC00 + (v & 0x3FF))}; }
    return std::wstring(1, (wchar_t)v);
  }
  return L"";
}

double StdFontWidth(const std::string& base, wchar_t c) {
  std::string n = base;
  for (auto& ch : n) ch = (char)tolower((unsigned char)ch);
  if (n.find("courier") != std::string::npos) return 600;
  bool times = n.find("times") != std::string::npos;
  bool bold = n.find("bold") != std::string::npos;
  if (c >= 0x20 && c <= 0x7E) return times ? kTimes[c - 0x20] : bold ? kHelvB[c - 0x20] : kHelv[c - 0x20];
  if (c == 0xA0) return times ? 250 : 278;
  if (c >= 0x2E80) return 1000;
  return times ? 500 : 556;
}

int WinAnsiCode(wchar_t c) {
  if (c >= 0x20 && c <= 0x7E) return c;
  if (c >= 0xA0 && c <= 0xFF) return c;
  for (int i = 0; i < 32; i++) if (kWinHigh[i] == c && c != 0x2022) return 0x80 + i;
  if (c == 0x2022) return 0x95;
  return 0;
}

// Decoded parts of the page /Contents (a stream or an array of streams).
static std::vector<std::string> ContentParts(Document& doc, const Page& pg) {
  std::vector<std::string> parts;
  P c = doc.Resolve(pg.dict->Get("Contents"));
  if (c && c->t == T::Stream) { parts.emplace_back(); if (!doc.Decode(c, parts.back())) parts.back().clear(); }
  else if (c && c->t == T::Array) {
    for (auto& x : c->a) { parts.emplace_back(); if (!doc.Decode(doc.Resolve(x), parts.back())) parts.back().clear(); }
  }
  return parts;
}

bool RemoveRuns(Document& doc, Page& pg, const PageText& t, const std::vector<int>& runs) {
  std::set<int> ops;
  for (int r : runs) {
    if (r < 0 || r >= (int)t.runs.size()) return false;
    for (int g = t.runs[r].first; g < t.runs[r].first + t.runs[r].count; g++) {
      int o = t.glyphs[g].op;
      if (o < 0 || o >= (int)t.ops.size() || t.ops[o].part < 0 || !t.ops[o].ok) return false;
      ops.insert(o);
    }
  }
  // an operation may only be removed when all its glyphs belong to the runs
  std::set<int> runSet(runs.begin(), runs.end());
  for (const TextGlyph& g : t.glyphs) if (ops.count(g.op) && !runSet.count(g.run)) return false;
  if (ops.empty()) return false;
  std::vector<std::string> parts = ContentParts(doc, pg);
  std::map<int, std::vector<const TextOp*>> byPart;
  for (int o : ops) {
    const TextOp& op = t.ops[o];
    if (op.part >= (int)parts.size() || op.end > parts[op.part].size() || op.start >= op.end) return false;
    byPart[op.part].push_back(&op);
  }
  for (auto& kv : byPart) {
    std::string& s = parts[kv.first];
    std::sort(kv.second.begin(), kv.second.end(), [](const TextOp* a, const TextOp* b) { return a->start > b->start; });
    for (const TextOp* op : kv.second) {
      std::string rep = "[" + Num(op->tj, 3) + "] TJ";
      if (op->kind == '\'') rep = "T* " + rep;
      else if (op->kind == '"') rep = Num(op->aw, 4) + " Tw " + Num(op->ac, 4) + " Tc T* " + rep;
      s.replace(op->start, op->end - op->start, rep);
    }
  }
  P c = doc.Resolve(pg.dict->Get("Contents"));
  std::vector<P> items;
  for (size_t k = 0; k < parts.size(); k++) {
    if (byPart.count((int)k)) items.push_back(doc.Ref(MakeFlateStream(parts[k])));
    else if (c && c->t == T::Array) items.push_back(c->a[k]);
    else items.push_back(pg.dict->Get("Contents"));
  }
  P d = Clone(pg.dict);
  d->Set("Contents", items.size() == 1 ? items[0] : MakeArr(items));
  pg.dict = d;
  return true;
}

PageText ExtractText(Document& doc, const Page& pg) {
  PageText out;
  Extractor ex(doc, out);
  // user space -> display space: inverse of Document::DisplayMatrix
  {
    std::string dm = doc.DisplayMatrix(pg);
    double v[6] = {1, 0, 0, 1, 0, 0};
    sscanf(dm.c_str(), "%lf %lf %lf %lf %lf %lf", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]);
    double det = v[0] * v[3] - v[1] * v[2];
    if (std::fabs(det) < 1e-12) det = 1;
    M6 inv;
    inv.a = v[3] / det; inv.b = -v[1] / det; inv.c = -v[2] / det; inv.d = v[0] / det;
    inv.e = -(v[4] * inv.a + v[5] * inv.c);
    inv.f = -(v[4] * inv.b + v[5] * inv.d);
    ex.toDisplay = inv;
  }
  std::string content;
  for (auto& part : ContentParts(doc, pg)) { ex.partStart.push_back(content.size()); content += part; content += '\n'; }
  ex.Run(content, pg.dict->Get("Resources"));
  // assemble the text
  out.glyphText.resize(out.glyphs.size(), 0);
  const TextGlyph* prev = nullptr;
  for (size_t i = 0; i < out.glyphs.size(); i++) {
    const TextGlyph& g = out.glyphs[i];
    if (prev) {
      float sz = std::max(1.0f, std::min(prev->size, g.size));
      bool sameLine;
      if (g.horizontal && prev->horizontal) sameLine = std::fabs(g.baseline - prev->baseline) < 0.5f * sz && g.x0 > prev->x0 - 2 * sz;
      else sameLine = !g.horizontal && !prev->horizontal && std::fabs((g.x0 + g.x1) / 2 - (prev->x0 + prev->x1) / 2) < 0.5f * sz;
      bool endWs = !out.text.empty() && IsWsChar(out.text.back());
      if (!sameLine) {
        if (!out.text.empty() && out.text.back() != L'\n') {
          while (!out.text.empty() && out.text.back() == L' ' && out.textGlyph.back() < 0) { out.text.pop_back(); out.textGlyph.pop_back(); }
          out.text += L'\n';
          out.textGlyph.push_back(-1);
        }
      } else if (!endWs && !g.space && !g.u.empty()) {
        float gap = g.horizontal ? g.x0 - prev->x1 : g.y0 - prev->y1;
        if (gap > 0.18f * sz) { out.text += L' '; out.textGlyph.push_back(-1); }
      }
    }
    out.glyphText[i] = (int)out.text.size();
    for (wchar_t ch : g.u) { out.text += ch; out.textGlyph.push_back((int)i); }
    if (!g.u.empty()) prev = &out.glyphs[i];
  }
  return out;
}

std::vector<std::pair<int, int>> FindText(const PageText& t, const std::wstring& needle0, bool matchCase, bool wholeWord) {
  std::vector<std::pair<int, int>> hits;
  // normalise: collapse white space, fold case
  std::wstring needle;
  for (wchar_t c : needle0) {
    if (IsWsChar(c)) { if (!needle.empty() && needle.back() != L' ') needle += L' '; }
    else needle += matchCase ? c : (wchar_t)towlower(c);
  }
  while (!needle.empty() && needle.back() == L' ') needle.pop_back();
  if (needle.empty()) return hits;
  std::wstring hay;
  std::vector<int> map;  // hay index -> text index
  for (size_t i = 0; i < t.text.size(); i++) {
    wchar_t c = t.text[i];
    if (IsWsChar(c)) { if (!hay.empty() && hay.back() == L' ') continue; hay += L' '; }
    else hay += matchCase ? c : (wchar_t)towlower(c);
    map.push_back((int)i);
  }
  size_t p = 0;
  while ((p = hay.find(needle, p)) != std::wstring::npos) {
    size_t e = p + needle.size() - 1;
    bool ok = true;
    if (wholeWord) {
      if (p > 0 && IsWordChar(hay[p - 1]) && IsWordChar(hay[p])) ok = false;
      if (e + 1 < hay.size() && IsWordChar(hay[e + 1]) && IsWordChar(hay[e])) ok = false;
    }
    if (ok) {
      int a = -1, b = -1;
      for (size_t k = p; k <= e && a < 0; k++) a = t.textGlyph[map[k]];
      for (size_t k = e + 1; k-- > p && b < 0;) b = t.textGlyph[map[k]];
      if (a >= 0 && b >= 0) hits.push_back({a, b});
    }
    p = e + 1;
  }
  return hits;
}

std::wstring RangeText(const PageText& t, int a, int b) {
  if (a > b) std::swap(a, b);
  if (a < 0 || b >= (int)t.glyphs.size()) return L"";
  size_t s = t.glyphText[a], e = t.glyphText[b] + t.glyphs[b].u.size();
  if (e < s) return L"";
  std::wstring r = t.text.substr(s, e - s);
  std::wstring o;
  for (wchar_t c : r) { if (c == L'\n') o += L"\r\n"; else o += c; }
  return o;
}

std::vector<TextRect> RangeRects(const PageText& t, int a, int b) {
  std::vector<TextRect> out;
  if (a > b) std::swap(a, b);
  a = std::max(a, 0);
  b = std::min(b, (int)t.glyphs.size() - 1);
  for (int i = a; i <= b; i++) {
    const TextGlyph& g = t.glyphs[i];
    if (g.x1 - g.x0 <= 0) continue;
    if (!out.empty()) {
      TextRect& r = out.back();
      const TextGlyph& p = t.glyphs[i - 1 >= a ? i - 1 : i];
      float sz = std::max(1.0f, g.size);
      bool same = g.horizontal && p.horizontal && std::fabs(g.baseline - p.baseline) < 0.5f * sz && g.x0 <= r.x1 + 1.5f * sz && g.x0 >= r.x0 - sz;
      if (same) {
        r.x0 = std::min(r.x0, g.x0); r.x1 = std::max(r.x1, g.x1);
        r.y0 = std::min(r.y0, g.y0); r.y1 = std::max(r.y1, g.y1);
        continue;
      }
    }
    out.push_back({g.x0, g.y0, g.x1, g.y1});
  }
  return out;
}

int GlyphAt(const PageText& t, float x, float y, bool nearest) {
  int best = -1;
  float bd = 1e30f;
  for (int i = 0; i < (int)t.glyphs.size(); i++) {
    const TextGlyph& g = t.glyphs[i];
    if (x >= g.x0 && x <= g.x1 && y >= g.y0 && y <= g.y1) return i;
    if (!nearest) continue;
    float dx = x < g.x0 ? g.x0 - x : x > g.x1 ? x - g.x1 : 0;
    float dy = y < g.y0 ? g.y0 - y : y > g.y1 ? y - g.y1 : 0;
    float d = dx + dy * 4;
    if (d < bd) { bd = d; best = i; }
  }
  return best;
}

int RunAt(const PageText& t, float x, float y) {
  for (int i = 0; i < (int)t.runs.size(); i++) {
    const TextRun& r = t.runs[i];
    if (x >= r.x0 - 1 && x <= r.x1 + 1 && y >= r.y0 - 1 && y <= r.y1 + 1) return i;
  }
  return -1;
}

}  // namespace qcsd::pdf
