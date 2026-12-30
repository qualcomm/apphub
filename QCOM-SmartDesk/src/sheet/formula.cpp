// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// Workbook model, formula evaluator (spreadsheet-compatible subset) and number formats.
#include "sheet.h"
#include <cmath>
#include <algorithm>
#include <functional>
#include <cwctype>
#include <memory>

namespace qcsd {

// ------------------------------------------------------------------ A1 helpers
std::wstring ColName(int c) {
  std::wstring s;
  c++;
  while (c > 0) { int m = (c - 1) % 26; s.insert(s.begin(), (wchar_t)(L'A' + m)); c = (c - 1) / 26; }
  return s;
}
std::wstring CellName(int r, int c) { return ColName(c) + std::to_wstring(r + 1); }
bool ParseCellRef(const std::wstring& s0, int& r, int& c) {
  std::wstring s;
  for (wchar_t ch : s0) if (ch != L'$') s += (wchar_t)towupper(ch);
  size_t i = 0;
  int col = 0;
  while (i < s.size() && s[i] >= L'A' && s[i] <= L'Z') { col = col * 26 + (s[i] - L'A' + 1); i++; if (col > kMaxCols) return false; }
  if (i == 0 || i == s.size()) return false;
  long row = 0;
  for (; i < s.size(); i++) { if (!iswdigit(s[i])) return false; row = row * 10 + (s[i] - L'0'); if (row > kMaxRows) return false; }
  if (row < 1) return false;
  r = (int)row - 1;
  c = col - 1;
  return true;
}
bool ParseRange(const std::wstring& s, int& r1, int& c1, int& r2, int& c2) {
  size_t k = s.find(L':');
  if (k == std::wstring::npos) { if (!ParseCellRef(s, r1, c1)) return false; r2 = r1; c2 = c1; return true; }
  if (!ParseCellRef(s.substr(0, k), r1, c1) || !ParseCellRef(s.substr(k + 1), r2, c2)) return false;
  if (r1 > r2) std::swap(r1, r2);
  if (c1 > c2) std::swap(c1, c2);
  return true;
}

void Sheet::UsedRange(int& maxR, int& maxC) const {
  maxR = maxC = -1;
  for (auto& kv : cells) {
    if (kv.second.input.empty() && kv.second.style == 0) continue;
    int r = (int)(kv.first >> 20), c = (int)(kv.first & 0xFFFFF);
    maxR = std::max(maxR, r);
    maxC = std::max(maxC, c);
  }
  for (auto& m : merges) { maxR = std::max(maxR, m.r2); maxC = std::max(maxC, m.c2); }
  for (auto& kv : spill) { maxR = std::max(maxR, (int)(kv.first >> 20)); maxC = std::max(maxC, (int)(kv.first & 0xFFFFF)); }
}
const Merge* Sheet::MergeAt(int r, int c) const {
  for (auto& m : merges) if (r >= m.r1 && r <= m.r2 && c >= m.c1 && c <= m.c2) return &m;
  return nullptr;
}

int Workbook::StyleIndex(const CellStyle& s) {
  for (size_t i = 0; i < styles.size(); i++) if (styles[i] == s) return (int)i;
  styles.push_back(s);
  return (int)styles.size() - 1;
}
int Workbook::FindSheet(const std::wstring& name) const {
  for (size_t i = 0; i < sheets.size(); i++) if (Lower(sheets[i].name) == Lower(name)) return (int)i;
  return -1;
}

// ------------------------------------------------------------------ dates
static long DaysFromCivil(int y, unsigned m, unsigned d) {
  y -= m <= 2;
  const long era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (long)doe - 719468;
}
double DateSerial(int y, int m, int d) {
  // normalise month overflow as spreadsheets do
  y += (m - 1) / 12; m = (m - 1) % 12 + 1;
  if (m <= 0) { m += 12; y--; }
  long days = DaysFromCivil(y, m, 1) + (d - 1) - DaysFromCivil(1899, 12, 30);
  return (double)days;
}
void SerialToDate(double serial, int& y, int& m, int& d) {
  long z = (long)floor(serial) + DaysFromCivil(1899, 12, 30) + 719468;
  const long era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = (unsigned)(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  y = (int)(yoe + era * 400);
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  d = (int)(doy - (153 * mp + 2) / 5 + 1);
  m = (int)(mp < 10 ? mp + 3 : mp - 9);
  y += m <= 2;
}

// ------------------------------------------------------------------ number parsing / formatting
bool ParseNumber(const std::wstring& s0, double& out, std::wstring* hint) {
  std::wstring s = Trim(s0);
  if (s.empty()) return false;
  // dates: yyyy-m-d or yyyy/m/d
  // split into digit groups and separators (no scanf: input can be any text)
  {
    std::vector<int> nums;
    std::wstring seps;
    bool ok = true;
    size_t i = 0;
    while (i < s.size() && ok) {
      if (!iswdigit(s[i])) { ok = false; break; }
      long v = 0;
      size_t st = i;
      while (i < s.size() && iswdigit(s[i]) && i - st < 6) v = v * 10 + (s[i++] - L'0');
      if (i < s.size() && iswdigit(s[i])) { ok = false; break; }
      nums.push_back((int)v);
      if (i < s.size()) { seps += s[i]; i++; if (i == s.size()) ok = false; }
    }
    if (ok && nums.size() == 3 && seps.size() == 2 && seps[0] == seps[1] && (seps[0] == L'-' || seps[0] == L'/') && nums[0] > 1899 && nums[0] < 10000 &&
        nums[1] >= 1 && nums[1] <= 12 && nums[2] >= 1 && nums[2] <= 31) {
      out = DateSerial(nums[0], nums[1], nums[2]);
      if (hint) *hint = seps[0] == L'-' ? L"yyyy-mm-dd" : L"yyyy/m/d";
      return true;
    }
    if (ok && (nums.size() == 2 || nums.size() == 3) && seps.find_first_not_of(L':') == std::wstring::npos && nums[0] < 24 && nums[1] < 60 &&
        (nums.size() == 2 || nums[2] < 60)) {
      out = (nums[0] * 3600 + nums[1] * 60 + (nums.size() == 3 ? nums[2] : 0)) / 86400.0;
      if (hint) *hint = nums.size() == 3 ? L"h:mm:ss" : L"h:mm";
      return true;
    }
  }
  std::wstring t;
  bool pct = false, cur = false, thousands = false;
  wchar_t curSym = 0;
  for (size_t i = 0; i < s.size(); i++) {
    wchar_t ch = s[i];
    if (ch == L',' ) { thousands = true; continue; }
    if (ch == L'%' && i == s.size() - 1) { pct = true; continue; }
    if ((ch == L'$' || ch == L'\u00A5' || ch == L'\uFFE5' || ch == L'\u20AC' || ch == L'\u00A3') && !cur) { cur = true; curSym = ch; continue; }
    if (ch == L' ') continue;
    t += ch;
  }
  if (t.empty()) return false;
  wchar_t* end = nullptr;
  double v = wcstod(t.c_str(), &end);
  if (!end || *end) return false;
  for (wchar_t ch : t) if (!(iswdigit(ch) || ch == L'.' || ch == L'-' || ch == L'+' || ch == L'e' || ch == L'E')) return false;
  if (pct) v /= 100;
  out = v;
  if (hint) {
    if (pct) *hint = L"0%";
    else if (cur) *hint = std::wstring(1, curSym) + L"#,##0.00";
    else if (thousands) *hint = L"#,##0";
  }
  return true;
}

static std::wstring GeneralNumber(double v) {
  if (v == 0) return L"0";
  if (std::isnan(v) || std::isinf(v)) return L"#NUM!";
  double a = fabs(v);
  wchar_t buf[64];
  if (a >= 1e11 || a < 1e-9) swprintf(buf, 64, L"%.5E", v);
  else {
    int digits = 10 - (int)std::max(0.0, floor(log10(a)) + 1);
    digits = std::max(0, std::min(10, digits));
    swprintf(buf, 64, L"%.*f", digits, v);
    std::wstring s = buf;
    if (s.find(L'.') != std::wstring::npos) {
      while (!s.empty() && s.back() == L'0') s.pop_back();
      if (!s.empty() && s.back() == L'.') s.pop_back();
    }
    if (s == L"-0") s = L"0";
    return s;
  }
  return buf;
}

static std::wstring GroupThousands(const std::wstring& intPart) {
  std::wstring r;
  int n = 0;
  for (size_t i = intPart.size(); i-- > 0;) {
    r.insert(r.begin(), intPart.at(i));
    if (++n % 3 == 0 && i > 0 && iswdigit(intPart[i - 1])) r.insert(r.begin(), L',');
  }
  return r;
}

static std::wstring FormatDate(double v, const std::wstring& code) {
  int y, m, d;
  SerialToDate(v, y, m, d);
  double frac = v - floor(v);
  int secs = (int)floor(frac * 86400 + 0.5);
  int hh = secs / 3600, mi = (secs / 60) % 60, ss = secs % 60;
  bool ampm = Lower(code).find(L"am/pm") != std::wstring::npos;
  static const wchar_t* months[] = {L"January", L"February", L"March", L"April", L"May", L"June", L"July", L"August", L"September", L"October", L"November", L"December"};
  static const wchar_t* days[] = {L"Sunday", L"Monday", L"Tuesday", L"Wednesday", L"Thursday", L"Friday", L"Saturday"};
  int wd = (int)(((long)floor(v) + 6) % 7);
  std::wstring out;
  bool lastWasHour = false;
  for (size_t i = 0; i < code.size();) {
    wchar_t c = code[i];
    wchar_t lc = (wchar_t)towlower(c);
    if (c == L'"') { size_t e = code.find(L'"', i + 1); if (e == std::wstring::npos) e = code.size(); out += code.substr(i + 1, e - i - 1); i = e + 1; continue; }
    if (c == L'\\' && i + 1 < code.size()) { out += code[i + 1]; i += 2; continue; }
    if (c == L'[') { size_t e = code.find(L']', i); i = e == std::wstring::npos ? code.size() : e + 1; continue; }
    size_t n = 1;
    while (i + n < code.size() && towlower(code[i + n]) == lc) n++;
    if (lc == L'y') { out += n <= 2 ? Fmt(L"%02d", y % 100) : Fmt(L"%04d", y); lastWasHour = false; }
    else if (lc == L'm') {
      // minutes if following an hour or followed by seconds
      size_t j = i + n;
      while (j < code.size() && (code[j] == L':' || code[j] == L' ')) j++;
      bool minute = lastWasHour || (j < code.size() && towlower(code[j]) == L's');
      if (minute) out += n >= 2 ? Fmt(L"%02d", mi) : Fmt(L"%d", mi);
      else if (n == 1) out += Fmt(L"%d", m);
      else if (n == 2) out += Fmt(L"%02d", m);
      else if (n == 3) out += std::wstring(months[m - 1]).substr(0, 3);
      else out += months[m - 1];
      lastWasHour = false;
    } else if (lc == L'd') {
      if (n == 1) out += Fmt(L"%d", d);
      else if (n == 2) out += Fmt(L"%02d", d);
      else if (n == 3) out += std::wstring(days[wd]).substr(0, 3);
      else out += days[wd];
      lastWasHour = false;
    } else if (lc == L'h') {
      int h = ampm ? ((hh + 11) % 12 + 1) : hh;
      out += n >= 2 ? Fmt(L"%02d", h) : Fmt(L"%d", h);
      lastWasHour = true;
    } else if (lc == L's') { out += n >= 2 ? Fmt(L"%02d", ss) : Fmt(L"%d", ss); lastWasHour = false; }
    else if (lc == L'a' && Lower(code.substr(i, 5)) == L"am/pm") { out += hh < 12 ? L"AM" : L"PM"; i += 5; continue; }
    else { out.append(n, c); if (c != L':' && c != L' ') lastWasHour = lastWasHour && false; }
    i += n;
  }
  return out;
}

static bool IsDateCode(const std::wstring& code) {
  bool inq = false;
  for (size_t i = 0; i < code.size(); i++) {
    wchar_t c = code[i];
    if (c == L'"') inq = !inq;
    if (inq) continue;
    if (c == L'[') { size_t e = code.find(L']', i); if (e == std::wstring::npos) break; i = e; continue; }
    wchar_t l = (wchar_t)towlower(c);
    if (l == L'y' || l == L'd' || l == L'h' || l == L's' || l == L'm') return true;
    if (c == L'0' || c == L'#') return false;
  }
  return false;
}

std::wstring FormatValue(const Value& v, const std::wstring& fmt0, bool* negRed) {
  if (negRed) *negRed = false;
  switch (v.t) {
    case Value::Empty: return L"";
    case Value::Str: return v.s;
    case Value::Err: return v.s;
    case Value::Bool: return v.n ? L"TRUE" : L"FALSE";
    default: break;
  }
  std::wstring fmt = fmt0;
  if (fmt.empty() || Lower(fmt) == L"general") return GeneralNumber(v.n);
  if (fmt == L"@") return GeneralNumber(v.n);
  // split sections
  std::vector<std::wstring> sec;
  {
    std::wstring cur;
    bool inq = false;
    for (wchar_t c : fmt) {
      if (c == L'"') inq = !inq;
      if (c == L';' && !inq) { sec.push_back(cur); cur.clear(); } else cur += c;
    }
    sec.push_back(cur);
  }
  double x = v.n;
  std::wstring code = sec.front();
  bool useNegSection = x < 0 && sec.size() >= 2;
  if (useNegSection) { code = sec[1]; x = -x; }
  else if (x == 0 && sec.size() >= 3) code = sec[2];
  if (Lower(code).find(L"[red]") != std::wstring::npos && negRed) *negRed = true;
  if (IsDateCode(code)) return FormatDate(v.n, code);
  {  // fractions: "# ?/?", "# ??/??", "?/4", "# ??/16"
    size_t sl = code.find(L'/');
    if (sl != std::wstring::npos && code.find(L'"') == std::wstring::npos && code.find(L'?') != std::wstring::npos) {
      std::wstring numPart = code.substr(0, sl), den = code.substr(sl + 1);
      size_t sp = numPart.find_last_of(L' ');
      bool whole = sp != std::wstring::npos && numPart.substr(0, sp).find_first_of(L"#0") != std::wstring::npos;
      int fixedDen = 0, digits = 0;
      for (wchar_t ch : den) { if (iswdigit(ch)) fixedDen = fixedDen * 10 + (ch - L'0'); else if (ch == L'?' || ch == L'#' || ch == L'0') digits++; }
      bool neg = x < 0;
      double a = fabs(x), ip = whole ? floor(a) : 0, fr = a - ip;
      long n = 0, d = 1;
      if (fixedDen > 0) { d = fixedDen; n = (long)floor(fr * d + 0.5); }
      else {
        long maxD = digits >= 3 ? 999 : digits == 2 ? 99 : 9;
        double best = 2;
        for (long dd = 1; dd <= maxD; dd++) {
          long nn = (long)floor(fr * dd + 0.5);
          double e = fabs(fr - (double)nn / dd);
          if (e < best - 1e-12) { best = e; n = nn; d = dd; }
        }
      }
      if (n >= d && d > 0) { ip += n / d; n %= d; }
      std::wstring s;
      if (whole && (ip > 0 || n == 0)) s = Fmt(L"%.0f", ip);
      if (n > 0) { if (!s.empty()) s += L" "; s += Fmt(L"%ld/%ld", n, d); }
      if (s.empty()) s = L"0";
      return (neg && !useNegSection ? L"-" : L"") + s;
    }
  }
  // numeric
  std::wstring prefix, suffix, num;
  bool inNum = false, seenNum = false;
  for (size_t i = 0; i < code.size(); i++) {
    wchar_t c = code[i];
    if (c == L'[') { size_t e = code.find(L']', i); std::wstring tag = code.substr(i + 1, (e == std::wstring::npos ? code.size() : e) - i - 1);
      if (tag.size() > 1 && tag[0] == L'$') { size_t dash = tag.find(L'-'); std::wstring sym = tag.substr(1, dash == std::wstring::npos ? std::wstring::npos : dash - 1); (seenNum ? suffix : prefix) += sym; }
      i = e == std::wstring::npos ? code.size() : e; continue; }
    if (c == L'"') { size_t e = code.find(L'"', i + 1); if (e == std::wstring::npos) e = code.size(); (seenNum ? suffix : prefix) += code.substr(i + 1, e - i - 1); i = e; continue; }
    if (c == L'\\' && i + 1 < code.size()) { (seenNum ? suffix : prefix) += code[++i]; continue; }
    if (c == L'_' && i + 1 < code.size()) { i++; (seenNum ? suffix : prefix) += L' '; continue; }
    if (c == L'*') { i++; continue; }
    if (c == L'0' || c == L'#' || c == L'?' || c == L'.' || (c == L',' && inNum)) { num += c; inNum = true; seenNum = true; continue; }
    inNum = false;
    (seenNum ? suffix : prefix) += c;
  }
  bool pct = (prefix + suffix).find(L'%') != std::wstring::npos;
  if (pct) x *= 100;
  bool sci = Lower(code).find(L"e+") != std::wstring::npos;
  size_t dot = num.find(L'.');
  int decimals = 0;
  if (dot != std::wstring::npos) for (size_t i = dot + 1; i < num.size(); i++) if (num[i] == L'0' || num[i] == L'#' || num[i] == L'?') decimals++;
  bool group = num.find(L',') != std::wstring::npos;
  // trailing commas scale by 1000
  while (!num.empty() && num.back() == L',') { x /= 1000; num.pop_back(); group = num.find(L',') != std::wstring::npos; }
  if (sci) return prefix + Fmt(L"%.*E", decimals, x) + suffix;
  if (num.empty()) return prefix + suffix;
  wchar_t buf[96];
  swprintf(buf, 96, L"%.*f", decimals, fabs(x));
  std::wstring s = buf;
  std::wstring ip = s, fp;
  size_t d = s.find(L'.');
  if (d != std::wstring::npos) { ip = s.substr(0, d); fp = s.substr(d); }
  int minInt = 0;
  for (size_t i = 0; i < (dot == std::wstring::npos ? num.size() : dot); i++) if (num[i] == L'0') minInt++;
  if (ip == L"0" && minInt == 0) ip = L"";
  while ((int)ip.size() < minInt) ip.insert(ip.begin(), L'0');
  if (group) ip = GroupThousands(ip);
  bool neg = x < 0 && !useNegSection && s != L"0" && std::stod(s) != 0;
  return (neg ? L"-" : L"") + prefix + ip + fp + suffix;
}

std::wstring ValueToEditText(const Cell& c) { return c.input; }

// ------------------------------------------------------------------ evaluator
namespace {

struct Arr {
  int rows = 0, cols = 0;
  std::vector<Value> v;
  const Value& at(int r, int c) const { return v[(size_t)r * cols + c]; }
  Value& at(int r, int c) { return v[(size_t)r * cols + c]; }
};
using ArrP = std::shared_ptr<Arr>;

struct Opnd {
  Value v;
  bool range = false;
  int sh = 0, r1 = 0, c1 = 0, r2 = 0, c2 = 0;
  ArrP arr;  // computed array (dynamic array functions, element-wise operators)
};

static bool SameValue(const Value& a, const Value& b) { return a.t == b.t && a.n == b.n && a.s == b.s; }

struct Evaluator {
  Workbook& wb;
  std::unordered_map<uint64_t, int>& state;
  int sheet = 0;
  const wchar_t* p = nullptr;
  bool syntaxErr = false;
  bool cached = false;  // use stored results of formula cells (no recalculation)
  std::vector<std::pair<std::wstring, Opnd>>* scope = nullptr;  // LET names
  std::vector<std::pair<std::wstring, Opnd>> ownScope;

  Evaluator(Workbook& w, std::unordered_map<uint64_t, int>& s) : wb(w), state(s) { scope = &ownScope; }

  static uint64_t SKey(int sh, int r, int c) { return ((uint64_t)sh << 42) | CellKey(r, c); }

  Value CellValue(int sh, int r, int c) {
    if (sh < 0 || sh >= (int)wb.sheets.size()) return Value::Error(L"#REF!");
    Sheet& S = wb.sheets[sh];
    Cell* cell = S.Get(r, c);
    if (!cell || cell->input.empty()) {
      if (!S.spill.empty()) { auto it = S.spill.find(CellKey(r, c)); if (it != S.spill.end()) return it->second; }
      return cell ? cell->v : Value();
    }
    if (!cell->IsFormula()) return cell->v;
    if (cached) return cell->v;
    uint64_t k = SKey(sh, r, c);
    int stt = state[k];
    if (stt == 2) return cell->v;
    if (stt == 1) return Value::Error(L"#CIRC!");
    state[k] = 1;
    Evaluator sub(wb, state);
    sub.sheet = sh;
    Opnd o = sub.RunO(cell->input.c_str() + 1);
    if (sub.syntaxErr) { ApplySpill(S, r, c, *cell, nullptr); cell->v = Value::Error(L"#NAME?"); }
    else if (sub.IsMulti(o)) {
      ArrP a = sub.ToArr(o);
      bool blocked = false;
      for (int i = 0; i < a->rows && !blocked; i++)
        for (int j = 0; j < a->cols; j++) {
          if (!i && !j) continue;
          if (r + i >= kMaxRows || c + j >= kMaxCols) { blocked = true; break; }
          const Cell* t = S.Get(r + i, c + j);
          if ((t && !t->input.empty()) || S.MergeAt(r + i, c + j)) { blocked = true; break; }
        }
      if (blocked) { ApplySpill(S, r, c, *cell, nullptr); cell->v = Value::Error(L"#SPILL!"); }
      else {
        for (auto& x : a->v) if (x.t == Value::Empty) x = Value::Number(0);
        ApplySpill(S, r, c, *cell, a);
        cell->v = a->at(0, 0);
      }
    } else {
      ApplySpill(S, r, c, *cell, nullptr);
      Value v = sub.Deref(o);
      cell->v = v.t == Value::Empty ? Value::Number(0) : v;
    }
    state[k] = 2;
    return cell->v;
  }
  void ApplySpill(Sheet& S, int r, int c, Cell& cell, const ArrP& a) {
    int nr = a ? a->rows : 0, nc = a ? a->cols : 0;
    if (nr == 1 && nc == 1) nr = nc = 0;
    if (nr == cell.spillRows && nc == cell.spillCols) {
      bool same = true;
      for (int i = 0; i < nr && same; i++)
        for (int j = 0; j < nc; j++) {
          if (!i && !j) continue;
          auto it = S.spill.find(CellKey(r + i, c + j));
          if (it == S.spill.end() || !SameValue(it->second, a->at(i, j))) { same = false; break; }
        }
      if (same) return;
    }
    for (int i = 0; i < cell.spillRows; i++)
      for (int j = 0; j < cell.spillCols; j++) if (i || j) S.spill.erase(CellKey(r + i, c + j));
    for (int i = 0; i < nr; i++)
      for (int j = 0; j < nc; j++) if (i || j) S.spill[CellKey(r + i, c + j)] = a->at(i, j);
    cell.spillRows = nr;
    cell.spillCols = nc;
    wb.spillChanged = true;
  }

  Opnd RunO(const wchar_t* src) {
    p = src;
    Opnd o = Compare();
    Ws();
    if (*p) syntaxErr = true;
    return o;
  }
  Value Run(const wchar_t* src) {
    Opnd o = RunO(src);
    if (syntaxErr) return Value::Error(L"#NAME?");
    Value v = Deref(o);
    if (v.t == Value::Empty) return Value::Number(0);
    return v;
  }

  void Ws() { while (*p == L' ' || *p == L'\t' || *p == L'\n' || *p == L'\r') p++; }

  Value Deref(const Opnd& o) {
    if (o.arr) return o.arr->v.empty() ? Value() : o.arr->v[0];
    if (!o.range) return o.v;
    if (o.r1 == o.r2 && o.c1 == o.c2) return CellValue(o.sh, o.r1, o.c1);
    return Value::Error(L"#VALUE!");
  }
  static bool IsMulti(const Opnd& o) { return o.arr ? (o.arr->rows * o.arr->cols != 1) : (o.range && (o.r1 != o.r2 || o.c1 != o.c2)); }
  // Materialises an operand as an array (whole rows/columns are clipped to the used range).
  ArrP ToArr(const Opnd& o) {
    if (o.arr) return o.arr;
    auto a = std::make_shared<Arr>();
    if (!o.range) { a->rows = a->cols = 1; a->v.push_back(o.v); return a; }
    int r2 = o.r2, c2 = o.c2;
    if (o.sh >= 0 && o.sh < (int)wb.sheets.size() && (r2 - o.r1 > 100000 || c2 - o.c1 > 2000)) {
      int mr, mc;
      wb.sheets[o.sh].UsedRange(mr, mc);
      if (r2 - o.r1 > 100000) r2 = std::max(o.r1, mr);
      if (c2 - o.c1 > 2000) c2 = std::max(o.c1, mc);
    }
    a->rows = r2 - o.r1 + 1;
    a->cols = c2 - o.c1 + 1;
    a->v.reserve((size_t)a->rows * a->cols);
    for (int r = o.r1; r <= r2; r++)
      for (int c = o.c1; c <= c2; c++) a->v.push_back(CellValue(o.sh, r, c));
    return a;
  }
  static Opnd FromArr(const ArrP& a) {
    Opnd o;
    if (a->rows * a->cols == 1) { o.v = a->v[0]; return o; }
    o.arr = a;
    return o;
  }
  static ArrP NewArr(int rows, int cols) {
    auto a = std::make_shared<Arr>();
    a->rows = rows; a->cols = cols;
    a->v.resize((size_t)rows * cols);
    return a;
  }
  // Element-wise binary operation with spreadsheet broadcasting rules.
  template <class F> Opnd Binary(const Opnd& a, const Opnd& b, F op) {
    if (!IsMulti(a) && !IsMulti(b)) { Opnd r; r.v = op(Deref(a), Deref(b)); return r; }
    ArrP x = ToArr(a), y = ToArr(b);
    int R = std::max(x->rows, y->rows), C = std::max(x->cols, y->cols);
    ArrP res = NewArr(R, C);
    auto el = [](const ArrP& m, int r, int c) -> Value {
      int rr = m->rows == 1 ? 0 : r, cc = m->cols == 1 ? 0 : c;
      if (rr >= m->rows || cc >= m->cols) return Value::Error(L"#N/A");
      return m->at(rr, cc);
    };
    for (int r = 0; r < R; r++)
      for (int c = 0; c < C; c++) res->at(r, c) = op(el(x, r, c), el(y, r, c));
    return FromArr(res);
  }
  static bool ToNum(const Value& v, double& d) {
    if (v.t == Value::Num || v.t == Value::Bool) { d = v.n; return true; }
    if (v.t == Value::Empty) { d = 0; return true; }
    if (v.t == Value::Str) { std::wstring h; return ParseNumber(v.s, d, &h); }
    return false;
  }
  static std::wstring ToStr(const Value& v) {
    if (v.t == Value::Str || v.t == Value::Err) return v.s;
    if (v.t == Value::Bool) return v.n ? L"TRUE" : L"FALSE";
    if (v.t == Value::Empty) return L"";
    return FormatValue(v, L"General");
  }
  static bool ToBool(const Value& v, bool& b) {
    if (v.t == Value::Num || v.t == Value::Bool || v.t == Value::Empty) { b = v.n != 0; return true; }
    if (v.t == Value::Str) {
      std::wstring l = Lower(v.s);
      if (l == L"true") { b = true; return true; }
      if (l == L"false") { b = false; return true; }
    }
    return false;
  }

  Opnd Compare() {
    Opnd a = Concat();
    for (;;) {
      Ws();
      int op = 0;
      if (p[0] == L'<' && p[1] == L'=') { op = 1; p += 2; }
      else if (p[0] == L'>' && p[1] == L'=') { op = 2; p += 2; }
      else if (p[0] == L'<' && p[1] == L'>') { op = 3; p += 2; }
      else if (p[0] == L'<') { op = 4; p++; }
      else if (p[0] == L'>') { op = 5; p++; }
      else if (p[0] == L'=') { op = 6; p++; }
      else return a;
      Opnd b = Concat();
      a = Binary(a, b, [op](const Value& x, const Value& y) {
        if (x.t == Value::Err) return x;
        if (y.t == Value::Err) return y;
        int cmp = CompareValues(x, y);
        bool res = op == 1 ? cmp <= 0 : op == 2 ? cmp >= 0 : op == 3 ? cmp != 0 : op == 4 ? cmp < 0 : op == 5 ? cmp > 0 : cmp == 0;
        return Value::Boolean(res);
      });
    }
  }
  static int CompareValues(const Value& x, const Value& y) {
    bool xs = x.t == Value::Str, ys = y.t == Value::Str;
    if (xs && ys) { std::wstring a = Lower(x.s), b = Lower(y.s); return a < b ? -1 : a > b ? 1 : 0; }
    if (x.t == Value::Empty && ys) return y.s.empty() ? 0 : -1;
    if (y.t == Value::Empty && xs) return x.s.empty() ? 0 : 1;
    if (xs) return 1;  // text > numbers
    if (ys) return -1;
    return x.n < y.n ? -1 : x.n > y.n ? 1 : 0;
  }

  Opnd Concat() {
    Opnd a = Additive();
    for (;;) {
      Ws();
      if (*p != L'&') return a;
      p++;
      Opnd b = Additive();
      a = Binary(a, b, [](const Value& x, const Value& y) {
        if (x.t == Value::Err) return x;
        if (y.t == Value::Err) return y;
        return Value::Text(ToStr(x) + ToStr(y));
      });
    }
  }
  static Value ArithV(const Value& x, const Value& y, wchar_t op) {
    if (x.t == Value::Err) return x;
    if (y.t == Value::Err) return y;
    double u, w;
    if (!ToNum(x, u) || !ToNum(y, w)) return Value::Error(L"#VALUE!");
    double res = 0;
    switch (op) {
      case L'+': res = u + w; break;
      case L'-': res = u - w; break;
      case L'*': res = u * w; break;
      case L'/': if (w == 0) return Value::Error(L"#DIV/0!"); res = u / w; break;
      case L'^': res = pow(u, w); break;
    }
    if (std::isnan(res) || std::isinf(res)) return Value::Error(L"#NUM!");
    return Value::Number(res);
  }
  Opnd Arith(const Opnd& a, const Opnd& b, wchar_t op) {
    return Binary(a, b, [op](const Value& x, const Value& y) { return ArithV(x, y, op); });
  }
  Opnd Additive() {
    Opnd a = Term();
    for (;;) {
      Ws();
      if (*p != L'+' && *p != L'-') return a;
      wchar_t op = *p++;
      Opnd b = Term();
      a = Arith(a, b, op);
    }
  }
  Opnd Term() {
    Opnd a = Power();
    for (;;) {
      Ws();
      if (*p != L'*' && *p != L'/') return a;
      wchar_t op = *p++;
      Opnd b = Power();
      a = Arith(a, b, op);
    }
  }
  Opnd Power() {
    Opnd a = Unary();
    for (;;) {
      Ws();
      if (*p != L'^') return a;
      p++;
      Opnd b = Unary();
      a = Arith(a, b, L'^');
    }
  }
  Opnd Unary() {
    Ws();
    if (*p == L'-') { p++; Opnd z; z.v = Value::Number(0); Opnd b = Unary(); return Arith(z, b, L'-'); }
    if (*p == L'+') { p++; return Unary(); }
    Opnd a = Primary();
    Ws();
    while (*p == L'%') { p++; Opnd h; h.v = Value::Number(100); a = Arith(a, h, L'/'); Ws(); }
    return a;
  }

  bool ReadRef(const wchar_t*& q, int& r, int& c) {
    const wchar_t* s = q;
    if (*s == L'$') s++;
    int col = 0, n = 0;
    while (iswalpha(*s) && n < 4) { col = col * 26 + (towupper(*s) - L'A' + 1); s++; n++; }
    if (n == 0 || n > 3) return false;
    if (*s == L'$') s++;
    if (!iswdigit(*s)) return false;
    long row = 0;
    while (iswdigit(*s)) { row = row * 10 + (*s - L'0'); s++; if (row > kMaxRows) return false; }
    if (iswalnum(*s) || *s == L'(' || *s == L'_') return false;
    if (row < 1 || col > kMaxCols) return false;
    r = (int)row - 1;
    c = col - 1;
    q = s;
    return true;
  }

  Opnd Primary() {
    Ws();
    Opnd o;
    if (*p == L'(') {
      p++;
      o = Compare();
      Ws();
      if (*p == L')') p++; else syntaxErr = true;
      return o;
    }
    if (*p == L'{') {  // array constant {1,2;3,4}
      p++;
      std::vector<std::vector<Value>> rows(1);
      for (;;) {
        Ws();
        if (*p == L'}') { p++; break; }
        if (!*p) { syntaxErr = true; return o; }
        Opnd e = Compare();
        rows.back().push_back(Deref(e));
        Ws();
        if (*p == L',') { p++; continue; }
        if (*p == L';') { p++; rows.emplace_back(); continue; }
        if (*p == L'}') { p++; break; }
        syntaxErr = true;
        return o;
      }
      size_t nc = 0;
      for (auto& r : rows) nc = std::max(nc, r.size());
      if (nc == 0) { syntaxErr = true; return o; }
      ArrP a = NewArr((int)rows.size(), (int)nc);
      for (size_t i = 0; i < rows.size(); i++)
        for (size_t j = 0; j < nc; j++) a->at((int)i, (int)j) = j < rows[i].size() ? rows[i][j] : Value::Error(L"#N/A");
      return FromArr(a);
    }
    if (*p == L'"') {
      p++;
      std::wstring s;
      while (*p) {
        if (*p == L'"') { if (p[1] == L'"') { s += L'"'; p += 2; continue; } p++; break; }
        s += *p++;
      }
      o.v = Value::Text(s);
      return o;
    }
    if (iswdigit(*p) || (*p == L'.' && iswdigit(p[1]))) {
      wchar_t* e;
      double d = wcstod(p, &e);
      // "1:3" row range is not supported; plain number
      p = e;
      o.v = Value::Number(d);
      return o;
    }
    if (*p == L'#') {
      const wchar_t* s = p;
      while (*p && *p != L' ' && *p != L')' && *p != L',') p++;
      o.v = Value::Error(std::wstring(s, p - s).c_str());
      return o;
    }
    // sheet-qualified reference
    int sh = sheet;
    const wchar_t* save = p;
    if (*p == L'\'') {
      const wchar_t* s = ++p;
      while (*p && !(*p == L'\'' && p[1] != L'\'')) p += (*p == L'\'' ? 2 : 1);
      std::wstring name(s, p - s);
      if (*p == L'\'') p++;
      if (*p == L'!') { p++; sh = wb.FindSheet(name); if (sh < 0) { o.v = Value::Error(L"#REF!"); SkipRef(); return o; } }
      else { p = save; syntaxErr = true; return o; }
    } else {
      const wchar_t* s = p;
      while (iswalnum(*p) || *p == L'_' || *p == L'.' || *p > 0x7F) p++;
      if (*p == L'!' && p > s) {
        std::wstring name(s, p - s);
        p++;
        sh = wb.FindSheet(name);
        if (sh < 0) { o.v = Value::Error(L"#REF!"); SkipRef(); return o; }
      } else p = s;
    }
    int r1, c1;
    const wchar_t* q = p;
    if (ReadRef(q, r1, c1)) {
      p = q;
      o.range = true;
      o.sh = sh;
      o.r1 = o.r2 = r1;
      o.c1 = o.c2 = c1;
      if (*p == L':') {
        const wchar_t* q2 = p + 1;
        int r2, c2;
        if (ReadRef(q2, r2, c2)) {
          p = q2;
          o.r1 = std::min(r1, r2); o.r2 = std::max(r1, r2);
          o.c1 = std::min(c1, c2); o.c2 = std::max(c1, c2);
        }
      }
      return o;
    }
    // whole column A:A
    {
      const wchar_t* s = p;
      if (*s == L'$') s++;
      int c1x = 0, n = 0;
      while (iswalpha(*s) && n < 4) { c1x = c1x * 26 + (towupper(*s) - L'A' + 1); s++; n++; }
      if (n > 0 && n <= 3 && *s == L':') {
        const wchar_t* t = s + 1;
        if (*t == L'$') t++;
        int c2x = 0, m = 0;
        while (iswalpha(*t) && m < 4) { c2x = c2x * 26 + (towupper(*t) - L'A' + 1); t++; m++; }
        if (m > 0 && m <= 3 && !iswalnum(*t) && *t != L'(') {
          p = t;
          o.range = true; o.sh = sh;
          o.c1 = std::min(c1x, c2x) - 1; o.c2 = std::max(c1x, c2x) - 1;
          o.r1 = 0; o.r2 = kMaxRows - 1;
          return o;
        }
      }
    }
    // identifier: function or TRUE/FALSE
    const wchar_t* s = p;
    while (iswalnum(*p) || *p == L'_' || *p == L'.') p++;
    std::wstring name(s, p - s);
    for (auto& ch : name) ch = (wchar_t)towupper(ch);
    if (name.empty()) { syntaxErr = true; if (*p) p++; return o; }
    for (const wchar_t* pre : {L"_XLFN.", L"_XLWS.", L"_XLPM."})
      while (name.rfind(pre, 0) == 0) name = name.substr(6);
    Ws();
    if (*p == L'(' && name == L"LET") return LetCall();
    if (*p == L'(') {
      p++;
      std::vector<Opnd> args;
      Ws();
      if (*p == L')') p++;
      else {
        for (;;) {
          Ws();
          if (*p == L',' || *p == L')') { Opnd e; args.push_back(e); }
          else args.push_back(Compare());
          Ws();
          if (*p == L',') { p++; continue; }
          if (*p == L')') { p++; break; }
          syntaxErr = true;
          return o;
        }
      }
      return CallO(name, args);
    }
    for (size_t i = scope->size(); i-- > 0;)
      if ((*scope)[i].first == name) return (*scope)[i].second;
    if (name == L"TRUE") { o.v = Value::Boolean(true); return o; }
    if (name == L"FALSE") { o.v = Value::Boolean(false); return o; }
    o.v = Value::Error(L"#NAME?");
    return o;
  }
  // LET(name1, value1, [name2, value2, ...], calculation)
  Opnd LetCall() {
    p++;  // '('
    size_t mark = scope->size();
    Opnd res;
    for (;;) {
      Ws();
      const wchar_t* save = p;
      const wchar_t* s = p;
      while (iswalnum(*p) || *p == L'_' || *p == L'.' || *p > 0x7F) p++;
      std::wstring nm(s, p - s);
      for (auto& ch : nm) ch = (wchar_t)towupper(ch);
      while (nm.rfind(L"_XLPM.", 0) == 0) nm = nm.substr(6);
      Ws();
      int rr, cc;
      if (!nm.empty() && *p == L',' && !iswdigit(nm[0]) && !ParseCellRef(nm, rr, cc)) {
        p++;
        Opnd v = Compare();
        Ws();
        if (*p == L',') { p++; scope->push_back({nm, v}); continue; }
        syntaxErr = true;  // a name without a following calculation
        break;
      }
      p = save;
      res = Compare();
      Ws();
      if (*p == L')') p++; else syntaxErr = true;
      break;
    }
    scope->resize(mark);
    return res;
  }
  void SkipRef() { while (iswalnum(*p) || *p == L'$' || *p == L':') p++; }

  // Iterate over all values of the arguments; ranges visit existing cells only.
  void Each(const std::vector<Opnd>& args, const std::function<void(const Value&, bool)>& fn) {
    for (auto& a : args) {
      if (a.arr) { for (auto& v : a.arr->v) fn(v, true); continue; }
      if (!a.range) { fn(a.v, false); continue; }
      if (a.sh < 0 || a.sh >= (int)wb.sheets.size()) continue;
      Sheet& s = wb.sheets[a.sh];
      long long area = (long long)(a.r2 - a.r1 + 1) * (a.c2 - a.c1 + 1);
      if (area > (long long)s.cells.size() * 2 + 64) {
        std::vector<std::pair<int, int>> keys;
        for (auto& kv : s.cells) {
          int r = (int)(kv.first >> 20), c = (int)(kv.first & 0xFFFFF);
          if (r >= a.r1 && r <= a.r2 && c >= a.c1 && c <= a.c2) keys.push_back({r, c});
        }
        for (auto& kv : s.spill) {
          int r = (int)(kv.first >> 20), c = (int)(kv.first & 0xFFFFF);
          if (r >= a.r1 && r <= a.r2 && c >= a.c1 && c <= a.c2 && !s.Get(r, c)) keys.push_back({r, c});
        }
        std::sort(keys.begin(), keys.end());
        for (auto& k : keys) fn(CellValue(a.sh, k.first, k.second), true);
      } else {
        for (int r = a.r1; r <= a.r2; r++)
          for (int c = a.c1; c <= a.c2; c++) {
            if (!s.Get(r, c) && (s.spill.empty() || !s.spill.count(CellKey(r, c)))) { fn(Value(), true); continue; }
            fn(CellValue(a.sh, r, c), true);
          }
      }
    }
  }
  std::vector<double> Numbers(const std::vector<Opnd>& args, Value* err) {
    std::vector<double> v;
    Each(args, [&](const Value& x, bool fromRange) {
      if (x.t == Value::Err) { if (err && err->t != Value::Err) *err = x; return; }
      if (x.t == Value::Num) v.push_back(x.n);
      else if (!fromRange) { double d; if (ToNum(x, d)) v.push_back(d); else if (err && err->t != Value::Err) *err = Value::Error(L"#VALUE!"); }
    });
    return v;
  }
  Value Arg(const std::vector<Opnd>& a, size_t i) { return i < a.size() ? Deref(a[i]) : Value(); }
  bool NumArg(const std::vector<Opnd>& a, size_t i, double& d, Value& err) {
    Value v = Arg(a, i);
    if (v.t == Value::Err) { err = v; return false; }
    if (!ToNum(v, d)) { err = Value::Error(L"#VALUE!"); return false; }
    return true;
  }
  // Criteria matching for COUNTIF/SUMIF: ">5", "<>x", "=abc", "abc*"
  bool Matches(const Value& v, const Value& crit) {
    std::wstring c = ToStr(crit);
    std::wstring op;
    if (crit.t == Value::Str) {
      if (c.rfind(L">=", 0) == 0 || c.rfind(L"<=", 0) == 0 || c.rfind(L"<>", 0) == 0) { op = c.substr(0, 2); c = c.substr(2); }
      else if (!c.empty() && (c[0] == L'>' || c[0] == L'<' || c[0] == L'=')) { op = c.substr(0, 1); c = c.substr(1); }
    }
    double cn;
    std::wstring h;
    bool critNum = crit.t == Value::Num || ParseNumber(c, cn, &h);
    if (crit.t == Value::Num) cn = crit.n;
    if (critNum && (v.t == Value::Num)) {
      double x = v.n;
      if (op == L">") return x > cn;
      if (op == L"<") return x < cn;
      if (op == L">=") return x >= cn;
      if (op == L"<=") return x <= cn;
      if (op == L"<>") return x != cn;
      return x == cn;
    }
    std::wstring s = Lower(ToStr(v)), pat = Lower(c);
    bool eq;
    if (pat.find_first_of(L"*?") != std::wstring::npos) {
      std::function<bool(size_t, size_t)> wm = [&](size_t i, size_t j) -> bool {
        if (j == pat.size()) return i == s.size();
        if (pat[j] == L'*') { for (size_t k = i; k <= s.size(); k++) if (wm(k, j + 1)) return true; return false; }
        if (i < s.size() && (pat[j] == L'?' || pat[j] == s[i])) return wm(i + 1, j + 1);
        return false;
      };
      eq = wm(0, 0);
    } else eq = s == pat;
    if (op == L"<>") return !eq;
    if (op.empty() || op == L"=") return eq;
    return op == L">" ? s > pat : op == L"<" ? s < pat : op == L">=" ? s >= pat : s <= pat;
  }
  Value CellOf(const Opnd& rng, int dr, int dc) {
    return CellValue(rng.sh, rng.r1 + dr, rng.c1 + dc);
  }

  Value Call(const std::wstring& f, std::vector<Opnd>& a) {
    Value err;
    double x, y, z;
    if (f == L"SUM") { auto v = Numbers(a, &err); if (err.t == Value::Err) return err; double s = 0; for (double d : v) s += d; return Value::Number(s); }
    if (f == L"PRODUCT") { auto v = Numbers(a, &err); if (err.t == Value::Err) return err; double s = 1; for (double d : v) s *= d; return Value::Number(v.empty() ? 0 : s); }
    if (f == L"AVERAGE") { auto v = Numbers(a, &err); if (err.t == Value::Err) return err; if (v.empty()) return Value::Error(L"#DIV/0!"); double s = 0; for (double d : v) s += d; return Value::Number(s / v.size()); }
    if (f == L"MIN" || f == L"MAX") { auto v = Numbers(a, &err); if (err.t == Value::Err) return err; if (v.empty()) return Value::Number(0); return Value::Number(f == L"MIN" ? *std::min_element(v.begin(), v.end()) : *std::max_element(v.begin(), v.end())); }
    if (f == L"MEDIAN") { auto v = Numbers(a, &err); if (err.t == Value::Err) return err; if (v.empty()) return Value::Error(L"#NUM!"); std::sort(v.begin(), v.end()); size_t n = v.size(); return Value::Number(n % 2 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2); }
    if (f == L"STDEV" || f == L"STDEV.S" || f == L"VAR" || f == L"VAR.S" || f == L"STDEVP" || f == L"STDEV.P") {
      auto v = Numbers(a, &err); if (err.t == Value::Err) return err;
      bool pop = f == L"STDEVP" || f == L"STDEV.P";
      if (v.size() < (pop ? 1u : 2u)) return Value::Error(L"#DIV/0!");
      double m = 0; for (double d : v) m += d; m /= v.size();
      double s = 0; for (double d : v) s += (d - m) * (d - m);
      s /= pop ? v.size() : v.size() - 1;
      return Value::Number(f.rfind(L"VAR", 0) == 0 ? s : sqrt(s));
    }
    if (f == L"COUNT") { int n = 0; Each(a, [&](const Value& v, bool fr) { double d; if (v.t == Value::Num || (!fr && ToNum(v, d) && v.t != Value::Empty)) n++; }); return Value::Number(n); }
    if (f == L"COUNTA") { int n = 0; Each(a, [&](const Value& v, bool) { if (v.t != Value::Empty) n++; }); return Value::Number(n); }
    if (f == L"COUNTBLANK") {
      int n = 0;
      for (auto& r : a) if (r.range) for (int i = r.r1; i <= std::min(r.r2, r.r1 + 100000); i++) for (int j = r.c1; j <= r.c2; j++) { Value v = CellValue(r.sh, i, j); if (v.t == Value::Empty || (v.t == Value::Str && v.s.empty())) n++; }
      return Value::Number(n);
    }
    if (f == L"IF") {
      Value c = Arg(a, 0);
      if (c.t == Value::Err) return c;
      bool b;
      if (!ToBool(c, b)) return Value::Error(L"#VALUE!");
      if (b) return a.size() > 1 ? Arg(a, 1) : Value::Boolean(true);
      return a.size() > 2 ? Arg(a, 2) : Value::Boolean(false);
    }
    if (f == L"IFERROR") { Value v = Arg(a, 0); return v.t == Value::Err ? Arg(a, 1) : v; }
    if (f == L"IFNA") { Value v = Arg(a, 0); return (v.t == Value::Err && v.s == L"#N/A") ? Arg(a, 1) : v; }
    if (f == L"AND" || f == L"OR" || f == L"XOR") {
      int t = 0, n = 0;
      Value e;
      Each(a, [&](const Value& v, bool fr) { if (v.t == Value::Err) { e = v; return; } bool b; if (fr && v.t != Value::Num && v.t != Value::Bool) return; if (ToBool(v, b)) { n++; if (b) t++; } });
      if (e.t == Value::Err) return e;
      if (!n) return Value::Error(L"#VALUE!");
      return Value::Boolean(f == L"AND" ? t == n : f == L"OR" ? t > 0 : (t % 2) == 1);
    }
    if (f == L"NOT") { bool b; Value v = Arg(a, 0); if (v.t == Value::Err) return v; if (!ToBool(v, b)) return Value::Error(L"#VALUE!"); return Value::Boolean(!b); }
    if (f == L"ROUND" || f == L"ROUNDUP" || f == L"ROUNDDOWN") {
      if (!NumArg(a, 0, x, err)) return err;
      y = 0;
      if (a.size() > 1 && !NumArg(a, 1, y, err)) return err;
      double m = pow(10.0, (int)y);
      double v = x * m;
      if (f == L"ROUND") v = v >= 0 ? floor(v + 0.5 + 1e-9) : -floor(-v + 0.5 + 1e-9);
      else if (f == L"ROUNDUP") v = v >= 0 ? ceil(v - 1e-9) : -ceil(-v - 1e-9);
      else v = v >= 0 ? floor(v + 1e-9) : -floor(-v + 1e-9);
      return Value::Number(v / m);
    }
    if (f == L"INT") { if (!NumArg(a, 0, x, err)) return err; return Value::Number(floor(x)); }
    if (f == L"TRUNC") { if (!NumArg(a, 0, x, err)) return err; return Value::Number(x < 0 ? ceil(x) : floor(x)); }
    if (f == L"ABS") { if (!NumArg(a, 0, x, err)) return err; return Value::Number(fabs(x)); }
    if (f == L"SIGN") { if (!NumArg(a, 0, x, err)) return err; return Value::Number(x > 0 ? 1 : x < 0 ? -1 : 0); }
    if (f == L"SQRT") { if (!NumArg(a, 0, x, err)) return err; if (x < 0) return Value::Error(L"#NUM!"); return Value::Number(sqrt(x)); }
    if (f == L"EXP") { if (!NumArg(a, 0, x, err)) return err; return Value::Number(exp(x)); }
    if (f == L"LN") { if (!NumArg(a, 0, x, err)) return err; if (x <= 0) return Value::Error(L"#NUM!"); return Value::Number(log(x)); }
    if (f == L"LOG10") { if (!NumArg(a, 0, x, err)) return err; if (x <= 0) return Value::Error(L"#NUM!"); return Value::Number(log10(x)); }
    if (f == L"LOG") { if (!NumArg(a, 0, x, err)) return err; y = 10; if (a.size() > 1 && !NumArg(a, 1, y, err)) return err; if (x <= 0 || y <= 0 || y == 1) return Value::Error(L"#NUM!"); return Value::Number(log(x) / log(y)); }
    if (f == L"POWER") { if (!NumArg(a, 0, x, err) || !NumArg(a, 1, y, err)) return err; return Value::Number(pow(x, y)); }
    if (f == L"MOD") { if (!NumArg(a, 0, x, err) || !NumArg(a, 1, y, err)) return err; if (y == 0) return Value::Error(L"#DIV/0!"); return Value::Number(x - y * floor(x / y)); }
    if (f == L"PI") return Value::Number(3.14159265358979323846);
    if (f == L"SIN" || f == L"COS" || f == L"TAN") { if (!NumArg(a, 0, x, err)) return err; return Value::Number(f == L"SIN" ? sin(x) : f == L"COS" ? cos(x) : tan(x)); }
    if (f == L"CEILING" || f == L"FLOOR" || f == L"CEILING.MATH" || f == L"FLOOR.MATH") {
      if (!NumArg(a, 0, x, err)) return err;
      y = 1;
      if (a.size() > 1 && !NumArg(a, 1, y, err)) return err;
      if (y == 0) return Value::Number(0);
      return Value::Number((f[0] == L'C' ? ceil(x / y - 1e-12) : floor(x / y + 1e-12)) * y);
    }
    if (f == L"RAND") return Value::Number((double)rand() / ((double)RAND_MAX + 1));
    if (f == L"RANDBETWEEN") { if (!NumArg(a, 0, x, err) || !NumArg(a, 1, y, err)) return err; return Value::Number(floor(x + (y - x + 1) * ((double)rand() / ((double)RAND_MAX + 1)))); }
    if (f == L"TODAY" || f == L"NOW") {
      SYSTEMTIME st;
      GetLocalTime(&st);
      double d = DateSerial(st.wYear, st.wMonth, st.wDay);
      if (f == L"NOW") d += (st.wHour * 3600 + st.wMinute * 60 + st.wSecond) / 86400.0;
      return Value::Number(d);
    }
    if (f == L"DATE") { if (!NumArg(a, 0, x, err) || !NumArg(a, 1, y, err) || !NumArg(a, 2, z, err)) return err; return Value::Number(DateSerial((int)x, (int)y, (int)z)); }
    if (f == L"YEAR" || f == L"MONTH" || f == L"DAY") { if (!NumArg(a, 0, x, err)) return err; int yy, mm, dd; SerialToDate(x, yy, mm, dd); return Value::Number(f == L"YEAR" ? yy : f == L"MONTH" ? mm : dd); }
    if (f == L"WEEKDAY") { if (!NumArg(a, 0, x, err)) return err; return Value::Number((double)(((long)floor(x) + 6) % 7 + 1)); }
    if (f == L"HOUR" || f == L"MINUTE" || f == L"SECOND") { if (!NumArg(a, 0, x, err)) return err; int s = (int)floor((x - floor(x)) * 86400 + 0.5); return Value::Number(f == L"HOUR" ? s / 3600 : f == L"MINUTE" ? (s / 60) % 60 : s % 60); }
    if (f == L"LEN") { Value v = Arg(a, 0); if (v.t == Value::Err) return v; return Value::Number((double)ToStr(v).size()); }
    if (f == L"UPPER" || f == L"LOWER" || f == L"TRIM" || f == L"PROPER") {
      Value v = Arg(a, 0); if (v.t == Value::Err) return v;
      std::wstring s = ToStr(v);
      if (f == L"UPPER") for (auto& c : s) c = (wchar_t)towupper(c);
      else if (f == L"LOWER") for (auto& c : s) c = (wchar_t)towlower(c);
      else if (f == L"PROPER") { bool st = true; for (auto& c : s) { c = st ? (wchar_t)towupper(c) : (wchar_t)towlower(c); st = !iswalpha(c); } }
      else { std::wstring t; bool sp = false; for (wchar_t c : Trim(s)) { if (c == L' ') { if (!sp) t += c; sp = true; } else { t += c; sp = false; } } s = t; }
      return Value::Text(s);
    }
    if (f == L"LEFT" || f == L"RIGHT") {
      Value v = Arg(a, 0); if (v.t == Value::Err) return v;
      x = 1; if (a.size() > 1 && !NumArg(a, 1, x, err)) return err;
      std::wstring s = ToStr(v);
      size_t n = (size_t)std::max(0.0, x);
      if (n > s.size()) n = s.size();
      return Value::Text(f == L"LEFT" ? s.substr(0, n) : s.substr(s.size() - n));
    }
    if (f == L"MID") {
      Value v = Arg(a, 0); if (v.t == Value::Err) return v;
      if (!NumArg(a, 1, x, err) || !NumArg(a, 2, y, err)) return err;
      std::wstring s = ToStr(v);
      size_t st = (size_t)std::max(1.0, x) - 1;
      if (st >= s.size()) return Value::Text(L"");
      return Value::Text(s.substr(st, (size_t)std::max(0.0, y)));
    }
    if (f == L"FIND" || f == L"SEARCH") {
      std::wstring needle = ToStr(Arg(a, 0)), hay = ToStr(Arg(a, 1));
      x = 1; if (a.size() > 2 && !NumArg(a, 2, x, err)) return err;
      if (f == L"SEARCH") { needle = Lower(needle); hay = Lower(hay); }
      size_t k = hay.find(needle, (size_t)std::max(1.0, x) - 1);
      if (k == std::wstring::npos) return Value::Error(L"#VALUE!");
      return Value::Number((double)k + 1);
    }
    if (f == L"SUBSTITUTE") {
      std::wstring s = ToStr(Arg(a, 0)), o = ToStr(Arg(a, 1)), n = ToStr(Arg(a, 2));
      if (o.empty()) return Value::Text(s);
      size_t k = 0;
      while ((k = s.find(o, k)) != std::wstring::npos) { s.replace(k, o.size(), n); k += n.size(); }
      return Value::Text(s);
    }
    if (f == L"REPT") { std::wstring s = ToStr(Arg(a, 0)); if (!NumArg(a, 1, x, err)) return err; std::wstring r; for (int i = 0; i < (int)x && r.size() < 32767; i++) r += s; return Value::Text(r); }
    if (f == L"CONCATENATE" || f == L"CONCAT") {
      std::wstring s;
      Value e;
      Each(a, [&](const Value& v, bool) { if (v.t == Value::Err) e = v; else s += ToStr(v); });
      if (e.t == Value::Err) return e;
      return Value::Text(s);
    }
    if (f == L"TEXTJOIN") {
      std::wstring delim = ToStr(Arg(a, 0));
      bool skip = true; ToBool(Arg(a, 1), skip);
      std::vector<Opnd> rest(a.begin() + std::min<size_t>(2, a.size()), a.end());
      std::wstring s; bool first = true;
      Each(rest, [&](const Value& v, bool) { std::wstring t = ToStr(v); if (skip && t.empty()) return; if (!first) s += delim; s += t; first = false; });
      return Value::Text(s);
    }
    if (f == L"TEXT") { Value v = Arg(a, 0); if (v.t == Value::Err) return v; double d; if (!ToNum(v, d)) return Value::Text(ToStr(v)); return Value::Text(FormatValue(Value::Number(d), ToStr(Arg(a, 1)))); }
    if (f == L"VALUE") { Value v = Arg(a, 0); double d; if (ToNum(v, d)) return Value::Number(d); return Value::Error(L"#VALUE!"); }
    if (f == L"ISBLANK") return Value::Boolean(Arg(a, 0).t == Value::Empty);
    if (f == L"ISNUMBER") return Value::Boolean(Arg(a, 0).t == Value::Num);
    if (f == L"ISTEXT") return Value::Boolean(Arg(a, 0).t == Value::Str);
    if (f == L"ISERROR") return Value::Boolean(Arg(a, 0).t == Value::Err);
    if (f == L"NA") return Value::Error(L"#N/A");
    if (f == L"COUNTIF" || f == L"SUMIF" || f == L"AVERAGEIF") {
      if (a.empty() || !a[0].range) return Value::Error(L"#VALUE!");
      Value crit = Arg(a, 1);
      const Opnd& rng = a[0];
      const Opnd* sumR = (f != L"COUNTIF" && a.size() > 2 && a[2].range) ? &a[2] : &rng;
      double s{}; int n{};
      int r2 = std::min(rng.r2, rng.r1 + 200000);
      if (rng.r2 == kMaxRows - 1) { int mr, mc; wb.sheets[rng.sh].UsedRange(mr, mc); r2 = std::min(r2, mr); }
      for (int r = rng.r1; r <= r2; r++)
        for (int c = rng.c1; c <= rng.c2; c++) {
          if (!Matches(CellValue(rng.sh, r, c), crit)) continue;
          n++;
          Value sv = CellOf(*sumR, r - rng.r1, c - rng.c1);
          if (sv.t == Value::Num) s += sv.n;
        }
      if (f == L"COUNTIF") return Value::Number(n);
      if (f == L"SUMIF") return Value::Number(s);
      return n ? Value::Number(s / n) : Value::Error(L"#DIV/0!");
    }
    if (f == L"COUNTIFS" || f == L"SUMIFS" || f == L"AVERAGEIFS" || f == L"MAXIFS" || f == L"MINIFS") {
      size_t start = f == L"COUNTIFS" ? 0 : 1;
      if (a.size() < start + 2 || !a[start].range || (start && !a[0].range)) return Value::Error(L"#VALUE!");
      const Opnd& first = a[start];
      int rows = first.r2 - first.r1 + 1, cols = first.c2 - first.c1 + 1;
      for (size_t k = start; k < a.size(); k += 2)
        if (!a[k].range || a[k].r2 - a[k].r1 + 1 != rows || a[k].c2 - a[k].c1 + 1 != cols) return Value::Error(L"#VALUE!");
      if (start && (a[0].r2 - a[0].r1 + 1 != rows || a[0].c2 - a[0].c1 + 1 != cols)) return Value::Error(L"#VALUE!");
      if (first.r2 == kMaxRows - 1) { int mr, mc; wb.sheets[first.sh].UsedRange(mr, mc); rows = std::max(0, mr - first.r1 + 1); }
      std::vector<Value> crits;
      for (size_t k = start + 1; k < a.size(); k += 2) crits.push_back(Deref(a[k]));
      double s = 0, mx = -HUGE_VAL, mn = HUGE_VAL;
      int n{}, nums{};
      for (int dr = 0; dr < rows; dr++)
        for (int dc = 0; dc < cols; dc++) {
          bool ok = true;
          for (size_t k = start, ci = 0; k + 1 < a.size() && ok; k += 2, ci++) ok = Matches(CellOf(a[k], dr, dc), crits[ci]);
          if (!ok) continue;
          n++;
          if (start) {
            Value sv = CellOf(a[0], dr, dc);
            if (sv.t == Value::Num) { s += sv.n; nums++; mx = std::max(mx, sv.n); mn = std::min(mn, sv.n); }
          }
        }
      if (f == L"COUNTIFS") return Value::Number(n);
      if (f == L"SUMIFS") return Value::Number(s);
      if (f == L"AVERAGEIFS") return nums ? Value::Number(s / nums) : Value::Error(L"#DIV/0!");
      if (!nums) return Value::Number(0);
      return Value::Number(f == L"MAXIFS" ? mx : mn);
    }
    if (f == L"SUMPRODUCT") {
      if (a.empty()) return Value::Number(0);
      std::vector<ArrP> m;
      for (auto& r : a) m.push_back(ToArr(r));
      for (auto& x : m) if (x->rows != m[0]->rows || x->cols != m[0]->cols) return Value::Error(L"#VALUE!");
      double s = 0;
      for (size_t i = 0; i < m[0]->v.size(); i++) {
        double pr = 1;
        for (auto& x : m) { const Value& v = x->v[i]; if (v.t == Value::Err) return v; pr *= v.t == Value::Num ? v.n : 0; }
        s += pr;
      }
      return Value::Number(s);
    }
    if (f == L"VLOOKUP" || f == L"HLOOKUP") {
      Value key = Arg(a, 0);
      if (a.size() < 3 || !a[1].range) return Value::Error(L"#VALUE!");
      if (!NumArg(a, 2, x, err)) return err;
      bool approx = true;
      if (a.size() > 3) ToBool(Arg(a, 3), approx);
      const Opnd& t = a[1];
      bool v = f == L"VLOOKUP";
      int n = v ? t.r2 - t.r1 + 1 : t.c2 - t.c1 + 1;
      int idx = (int)x - 1;
      if (idx < 0 || idx > (v ? t.c2 - t.c1 : t.r2 - t.r1)) return Value::Error(L"#REF!");
      if (v && t.r2 == kMaxRows - 1) { int mr, mc; wb.sheets[t.sh].UsedRange(mr, mc); n = std::max(0, mr - t.r1 + 1); }
      int found = -1;
      for (int i = 0; i < n; i++) {
        Value c = v ? CellOf(t, i, 0) : CellOf(t, 0, i);
        int cmp = CompareValues(c, key);
        if (!approx) {
          if (cmp == 0 || (key.t == Value::Str && Matches(c, key))) { found = i; break; }
        } else {
          if (c.t == Value::Empty) continue;
          if (cmp <= 0) found = i; else break;
        }
      }
      if (found < 0) return Value::Error(L"#N/A");
      return v ? CellOf(t, found, idx) : CellOf(t, idx, found);
    }
    if (f == L"INDEX") {
      if (a.empty() || !a[0].range) return Value::Error(L"#VALUE!");
      x = 1; y = 1;
      if (a.size() > 1 && !NumArg(a, 1, x, err)) return err;
      if (a.size() > 2 && !NumArg(a, 2, y, err)) return err;
      const Opnd& t = a.front();
      if (t.r1 == t.r2 && a.size() == 2) { y = x; x = 1; }
      int r = (int)x - 1, c = (int)y - 1;
      if (r < 0 || c < 0 || r > t.r2 - t.r1 || c > t.c2 - t.c1) return Value::Error(L"#REF!");
      return CellOf(t, r, c);
    }
    if (f == L"MATCH") {
      Value key = Arg(a, 0);
      if (a.size() < 2 || !a[1].range) return Value::Error(L"#N/A");
      double type = 1;
      if (a.size() > 2 && !NumArg(a, 2, type, err)) return err;
      const Opnd& t = a[1];
      bool vert = t.c1 == t.c2;
      int n = vert ? t.r2 - t.r1 + 1 : t.c2 - t.c1 + 1;
      if (vert && t.r2 == kMaxRows - 1) { int mr, mc; wb.sheets[t.sh].UsedRange(mr, mc); n = std::max(0, mr - t.r1 + 1); }
      int found = -1;
      for (int i = 0; i < n; i++) {
        Value c = vert ? CellOf(t, i, 0) : CellOf(t, 0, i);
        int cmp = CompareValues(c, key);
        if (type == 0) { if (cmp == 0 || (key.t == Value::Str && Matches(c, key))) { found = i; break; } }
        else if (type > 0) { if (c.t == Value::Empty) continue; if (cmp <= 0) found = i; else break; }
        else { if (cmp >= 0) found = i; else break; }
      }
      return found < 0 ? Value::Error(L"#N/A") : Value::Number(found + 1);
    }
    if (f == L"ROW" || f == L"COLUMN") {
      if (a.empty() || !a[0].range) return Value::Error(L"#VALUE!");
      return Value::Number(f == L"ROW" ? a[0].r1 + 1 : a[0].c1 + 1);
    }
    if (f == L"ROWS" || f == L"COLUMNS") {
      if (a.empty() || !a[0].range) return Value::Number(1);
      return Value::Number(f == L"ROWS" ? a[0].r2 - a[0].r1 + 1 : a[0].c2 - a[0].c1 + 1);
    }
    if (f == L"CHOOSE") { if (!NumArg(a, 0, x, err)) return err; size_t k = (size_t)x; if (k < 1 || k >= a.size()) return Value::Error(L"#VALUE!"); return Deref(a[k]); }
    if (f == L"RANK" || f == L"RANK.EQ") {
      if (!NumArg(a, 0, x, err)) return err;
      if (a.size() < 2) return Value::Error(L"#N/A");
      std::vector<Opnd> one(a.begin() + 1, a.begin() + 2);
      auto v = Numbers(one, nullptr);
      bool asc = false; if (a.size() > 2) { double o; if (NumArg(a, 2, o, err)) asc = o != 0; }
      int rank = 1; bool present = false;
      for (double d : v) { if (d == x) present = true; if (asc ? d < x : d > x) rank++; }
      return present ? Value::Number(rank) : Value::Error(L"#N/A");
    }
    return Call2(f, a);
  }

  static bool Omitted(const std::vector<Opnd>& a, size_t i) { return i >= a.size() || (!a[i].range && !a[i].arr && a[i].v.t == Value::Empty); }
  static double DaysInMonth(int y, int m) { return DateSerial(y, m + 1, 1) - DateSerial(y, m, 1); }
  static bool Truthy(const Value& v, bool& b) {
    if (v.t == Value::Num || v.t == Value::Bool) { b = v.n != 0; return true; }
    if (v.t == Value::Empty) { b = false; return true; }
    return ToBool(v, b);
  }

  // Newer scalar functions (2010 and later).
  Value Call2(const std::wstring& f, std::vector<Opnd>& a) {
    Value err;
    double x, y, z;
    if (f == L"IFS") {
      for (size_t i = 0; i + 1 < a.size(); i += 2) {
        Value c = Arg(a, i);
        if (c.t == Value::Err) return c;
        bool b;
        if (!Truthy(c, b)) return Value::Error(L"#VALUE!");
        if (b) return Arg(a, i + 1);
      }
      return Value::Error(L"#N/A");
    }
    if (f == L"SWITCH") {
      if (a.size() < 3) return Value::Error(L"#VALUE!");
      Value e = Arg(a, 0);
      if (e.t == Value::Err) return e;
      size_t i = 1;
      for (; i + 1 < a.size(); i += 2) {
        Value c = Arg(a, i);
        if ((c.t == Value::Str) == (e.t == Value::Str) && CompareValues(e, c) == 0) return Arg(a, i + 1);
      }
      return i < a.size() ? Arg(a, i) : Value::Error(L"#N/A");
    }
    if (f == L"EOMONTH" || f == L"EDATE") {
      if (!NumArg(a, 0, x, err) || !NumArg(a, 1, y, err)) return err;
      if (x < 0) return Value::Error(L"#NUM!");
      int yy, mm, dd;
      SerialToDate(x, yy, mm, dd);
      int months = (int)(y < 0 ? ceil(y) : floor(y));
      if (f == L"EOMONTH") return Value::Number(DateSerial(yy, mm + months + 1, 1) - 1);
      int ty = yy, tm = mm + months;
      double first = DateSerial(ty, tm, 1);
      int fy, fm, fd;
      SerialToDate(first, fy, fm, fd);
      return Value::Number(first + std::min<double>(dd, DaysInMonth(fy, fm)) - 1);
    }
    if (f == L"DAYS") { if (!NumArg(a, 0, x, err) || !NumArg(a, 1, y, err)) return err; return Value::Number(floor(x) - floor(y)); }
    if (f == L"DATEDIF") {
      if (!NumArg(a, 0, x, err) || !NumArg(a, 1, y, err)) return err;
      std::wstring unit = ToStr(Arg(a, 2));
      for (auto& ch : unit) ch = (wchar_t)towupper(ch);
      x = floor(x); y = floor(y);
      if (x > y) return Value::Error(L"#NUM!");
      int y1, m1, d1, y2, m2, d2;
      SerialToDate(x, y1, m1, d1);
      SerialToDate(y, y2, m2, d2);
      int months = (y2 - y1) * 12 + (m2 - m1);
      if (d2 < d1) months--;
      if (unit == L"D") return Value::Number(y - x);
      if (unit == L"M") return Value::Number(months);
      if (unit == L"Y") return Value::Number(months / 12);
      if (unit == L"YM") return Value::Number(months % 12);
      if (unit == L"MD") {
        if (d2 >= d1) return Value::Number(d2 - d1);
        int py = y2, pm = m2 - 1;
        if (pm < 1) { pm = 12; py--; }
        return Value::Number(DaysInMonth(py, pm) - d1 + d2);
      }
      if (unit == L"YD") {
        double s = DateSerial(y2, m1, std::min<int>(d1, (int)DaysInMonth(y2, m1)));
        if (s > y) s = DateSerial(y2 - 1, m1, std::min<int>(d1, (int)DaysInMonth(y2 - 1, m1)));
        return Value::Number(y - s);
      }
      return Value::Error(L"#NUM!");
    }
    if (f == L"NETWORKDAYS" || f == L"WORKDAY") {
      if (!NumArg(a, 0, x, err) || !NumArg(a, 1, y, err)) return err;
      std::set<long> hol;
      if (a.size() > 2) { std::vector<Opnd> h(a.begin() + 2, a.begin() + 3); for (double d : Numbers(h, nullptr)) hol.insert((long)floor(d)); }
      auto work = [&](long d) { long w = ((d % 7) + 7 + 6) % 7; return w != 0 && w != 6 && !hol.count(d); };
      if (f == L"NETWORKDAYS") {
        long s = (long)floor(x), e = (long)floor(y), sign = 1;
        if (s > e) { std::swap(s, e); sign = -1; }
        if (e - s > 400000) return Value::Error(L"#NUM!");
        long n = 0;
        for (long d = s; d <= e; d++) if (work(d)) n++;
        return Value::Number((double)(n * sign));
      }
      long d = (long)floor(x), left = (long)(y < 0 ? ceil(y) : floor(y)), step = left < 0 ? -1 : 1;
      if (labs(left) > 300000) return Value::Error(L"#NUM!");
      while (left) { d += step; if (work(d)) left -= step; }
      return Value::Number((double)d);
    }
    if (f == L"DATEVALUE" || f == L"TIMEVALUE") {
      Value v = Arg(a, 0);
      if (v.t == Value::Err) return v;
      if (v.t != Value::Str) return Value::Error(L"#VALUE!");
      double d;
      if (!ParseDateText(v.s, d)) return Value::Error(L"#VALUE!");
      return Value::Number(f == L"DATEVALUE" ? floor(d) : d - floor(d));
    }
    if (f == L"PMT" || f == L"FV" || f == L"PV" || f == L"NPER") {
      double r, n, p3, opt4 = 0, type = 0;
      if (!NumArg(a, 0, r, err) || !NumArg(a, 1, n, err) || !NumArg(a, 2, p3, err)) return err;
      if (!Omitted(a, 3) && !NumArg(a, 3, opt4, err)) return err;
      if (!Omitted(a, 4) && !NumArg(a, 4, type, err)) return err;
      double t = type != 0 ? 1 : 0;
      double res;
      if (f == L"PMT") {  // PMT(rate, nper, pv, [fv], [type])
        if (n == 0) return Value::Error(L"#NUM!");
        if (r == 0) res = -(p3 + opt4) / n;
        else { double q = pow(1 + r, n); res = -(r * (opt4 + p3 * q)) / ((1 + r * t) * (q - 1)); }
      } else if (f == L"FV") {  // FV(rate, nper, pmt, [pv], [type])
        if (r == 0) res = -(opt4 + p3 * n);
        else { double q = pow(1 + r, n); res = -(opt4 * q + p3 * (1 + r * t) * (q - 1) / r); }
      } else if (f == L"PV") {  // PV(rate, nper, pmt, [fv], [type])
        if (r == 0) res = -(opt4 + p3 * n);
        else { double q = pow(1 + r, n); res = -(opt4 + p3 * (1 + r * t) * (q - 1) / r) / q; }
      } else {  // NPER(rate, pmt, pv, [fv], [type])
        double pmt = n, pv = p3, fv = opt4;
        if (r == 0) { if (pmt == 0) return Value::Error(L"#NUM!"); res = -(pv + fv) / pmt; }
        else {
          double num = pmt * (1 + r * t) - fv * r, den = pmt * (1 + r * t) + pv * r;
          if (num / den <= 0) return Value::Error(L"#NUM!");
          res = log(num / den) / log(1 + r);
        }
      }
      if (std::isnan(res) || std::isinf(res)) return Value::Error(L"#NUM!");
      return Value::Number(res);
    }
    if (f == L"RATE") {
      double n, pmt, pv, fv = 0, type = 0, g = 0.1;
      if (!NumArg(a, 0, n, err) || !NumArg(a, 1, pmt, err) || !NumArg(a, 2, pv, err)) return err;
      if (!Omitted(a, 3) && !NumArg(a, 3, fv, err)) return err;
      if (!Omitted(a, 4) && !NumArg(a, 4, type, err)) return err;
      if (!Omitted(a, 5) && !NumArg(a, 5, g, err)) return err;
      double t = type != 0 ? 1 : 0;
      auto F = [&](double r) { if (fabs(r) < 1e-12) return pv + pmt * n + fv; double q = pow(1 + r, n); return pv * q + pmt * (1 + r * t) * (q - 1) / r + fv; };
      double r = g;
      for (int i = 0; i < 100; i++) {
        double fr = F(r), h = 1e-7, d = (F(r + h) - fr) / h;
        if (d == 0 || std::isnan(d)) break;
        double nr = r - fr / d;
        if (fabs(nr - r) < 1e-10) return Value::Number(nr);
        r = nr;
        if (r <= -1) r = -0.999;
      }
      return Value::Error(L"#NUM!");
    }
    if (f == L"NPV") {
      if (!NumArg(a, 0, x, err)) return err;
      std::vector<Opnd> rest(a.begin() + std::min<size_t>(1, a.size()), a.end());
      auto v = Numbers(rest, &err);
      if (err.t == Value::Err) return err;
      double s = 0;
      for (size_t i = 0; i < v.size(); i++) s += v[i] / pow(1 + x, (double)(i + 1));
      return Value::Number(s);
    }
    if (f == L"IRR") {
      std::vector<Opnd> one(a.begin(), a.begin() + std::min<size_t>(1, a.size()));
      auto v = Numbers(one, &err);
      if (err.t == Value::Err) return err;
      double g = 0.1;
      if (!Omitted(a, 1) && !NumArg(a, 1, g, err)) return err;
      bool pos = false, neg = false;
      for (double d : v) { if (d > 0) pos = true; if (d < 0) neg = true; }
      if (!pos || !neg) return Value::Error(L"#NUM!");
      double r = g;
      for (int it = 0; it < 100; it++) {
        double npv{}, d{};
        for (size_t i = 0; i < v.size(); i++) { double q = pow(1 + r, (double)i); npv += v[i] / q; d -= i * v[i] / (q * (1 + r)); }
        if (d == 0) break;
        double nr = r - npv / d;
        if (fabs(nr - r) < 1e-12) return Value::Number(nr);
        r = nr;
        if (r <= -1) r = -0.9999;
      }
      return Value::Error(L"#NUM!");
    }
    if (f == L"MROUND") {
      if (!NumArg(a, 0, x, err) || !NumArg(a, 1, y, err)) return err;
      if (y == 0) return Value::Number(0);
      if ((x > 0 && y < 0) || (x < 0 && y > 0)) return Value::Error(L"#NUM!");
      double q = x / y;
      return Value::Number(floor(q + 0.5 + 1e-9) * y);
    }
    if (f == L"EVEN" || f == L"ODD") {
      if (!NumArg(a, 0, x, err)) return err;
      double s = x < 0 ? -1 : 1, v = ceil(fabs(x) - 1e-12);
      if (f == L"EVEN") { if (fmod(v, 2) != 0) v++; }
      else { if (fmod(v, 2) == 0) v++; }
      return Value::Number(s * v);
    }
    if (f == L"QUOTIENT") { if (!NumArg(a, 0, x, err) || !NumArg(a, 1, y, err)) return err; if (y == 0) return Value::Error(L"#DIV/0!"); double q = x / y; return Value::Number(q < 0 ? ceil(q) : floor(q)); }
    if (f == L"ISEVEN" || f == L"ISODD") { if (!NumArg(a, 0, x, err)) return err; long long n = (long long)(x < 0 ? ceil(x) : floor(x)); return Value::Boolean((n % 2 == 0) == (f == L"ISEVEN")); }
    if (f == L"ISNA") { Value v = Arg(a, 0); return Value::Boolean(v.t == Value::Err && v.s == L"#N/A"); }
    if (f == L"ISERR") { Value v = Arg(a, 0); return Value::Boolean(v.t == Value::Err && v.s != L"#N/A"); }
    if (f == L"ISLOGICAL") return Value::Boolean(Arg(a, 0).t == Value::Bool);
    if (f == L"ISNONTEXT") return Value::Boolean(Arg(a, 0).t != Value::Str);
    if (f == L"TEXTBEFORE" || f == L"TEXTAFTER") {
      Value tv = Arg(a, 0);
      if (tv.t == Value::Err) return tv;
      std::wstring t = ToStr(tv), d = ToStr(Arg(a, 1));
      double inst = 1, mode = 0, mend = 0;
      if (!Omitted(a, 2) && !NumArg(a, 2, inst, err)) return err;
      if (!Omitted(a, 3) && !NumArg(a, 3, mode, err)) return err;
      if (!Omitted(a, 4) && !NumArg(a, 4, mend, err)) return err;
      int n = (int)inst;
      if (n == 0 || abs(n) > (int)t.size() + 1) return Value::Error(L"#VALUE!");
      std::wstring ht = mode ? Lower(t) : t, hd = mode ? Lower(d) : d;
      std::vector<size_t> pos;
      if (!hd.empty()) for (size_t k = ht.find(hd); k != std::wstring::npos; k = ht.find(hd, k + hd.size())) pos.push_back(k);
      else for (size_t k = 0; k <= t.size(); k++) pos.push_back(k);
      long long idx = n > 0 ? n - 1 : (long long)pos.size() + n;
      size_t at;
      bool found = idx >= 0 && idx < (long long)pos.size();
      if (found) at = pos[(size_t)idx];
      else if (mend && n > 0 && idx == (long long)pos.size()) { at = t.size(); found = true; d.clear(); }
      else if (mend && n < 0 && idx == -1) { at = 0; found = true; d.clear(); }
      if (!found) return a.size() > 5 ? Arg(a, 5) : Value::Error(L"#N/A");
      if (f == L"TEXTBEFORE") return Value::Text(t.substr(0, at));
      return Value::Text(t.substr(std::min(t.size(), at + d.size())));
    }
    if (f == L"CHAR") {
      if (!NumArg(a, 0, x, err)) return err;
      int n = (int)x;
      if (n < 1 || n > 255) return Value::Error(L"#VALUE!");
      char ch = (char)n;
      wchar_t w = (wchar_t)n;
      if (n >= 128) MultiByteToWideChar(1252, 0, &ch, 1, &w, 1);
      return Value::Text(std::wstring(1, w));
    }
    if (f == L"CODE") {
      std::wstring s = ToStr(Arg(a, 0));
      if (s.empty()) return Value::Error(L"#VALUE!");
      if (s[0] < 128) return Value::Number(s[0]);
      char ch = 0;
      BOOL used = FALSE;
      if (WideCharToMultiByte(1252, 0, s.c_str(), 1, &ch, 1, nullptr, &used) != 1 || used) return Value::Number(63);
      return Value::Number((unsigned char)ch);
    }
    if (f == L"UNICHAR") {
      if (!NumArg(a, 0, x, err)) return err;
      long n = (long)x;
      if (n < 1 || n > 0x10FFFF || (n >= 0xD800 && n <= 0xDFFF)) return Value::Error(L"#VALUE!");
      std::wstring s;
      if (n >= 0x10000) { n -= 0x10000; s += (wchar_t)(0xD800 + (n >> 10)); s += (wchar_t)(0xDC00 + (n & 0x3FF)); }
      else s += (wchar_t)n;
      return Value::Text(s);
    }
    if (f == L"UNICODE") {
      std::wstring s = ToStr(Arg(a, 0));
      if (s.empty()) return Value::Error(L"#VALUE!");
      if (s[0] >= 0xD800 && s[0] < 0xDC00 && s.size() > 1) return Value::Number(0x10000 + ((s[0] - 0xD800) << 10) + (s[1] - 0xDC00));
      return Value::Number(s[0]);
    }
    if (f == L"CEILING.PRECISE" || f == L"FLOOR.PRECISE" || f == L"ISO.CEILING") {
      if (!NumArg(a, 0, x, err)) return err;
      y = 1; if (!Omitted(a, 1) && !NumArg(a, 1, y, err)) return err;
      y = fabs(y);
      if (y == 0) return Value::Number(0);
      return Value::Number((f[0] == L'F' ? floor(x / y + 1e-12) : ceil(x / y - 1e-12)) * y);
    }
    (void)z;
    return Value::Error(L"#NAME?");
  }

  // Sort order used by SORT/SORTBY: numbers < text < logicals < errors; blanks last.
  static int SortCmp(const Value& x, const Value& y) {
    auto rank = [](const Value& v) { return v.t == Value::Num ? 0 : v.t == Value::Str ? 1 : v.t == Value::Bool ? 2 : v.t == Value::Err ? 3 : 4; };
    int a = rank(x), b = rank(y);
    if (a != b) return a < b ? -1 : 1;
    if (a == 1) {
      int c = CompareStringEx(LOCALE_NAME_USER_DEFAULT, LINGUISTIC_IGNORECASE, x.s.c_str(), -1, y.s.c_str(), -1, nullptr, nullptr, 0);
      return c == CSTR_LESS_THAN ? -1 : c == CSTR_GREATER_THAN ? 1 : 0;
    }
    if (a == 0 || a == 2) return x.n < y.n ? -1 : x.n > y.n ? 1 : 0;
    return 0;
  }
  static std::wstring RowKey(const Arr& m, int i, bool byCol) {
    std::wstring k;
    int n = byCol ? m.rows : m.cols;
    for (int j = 0; j < n; j++) {
      const Value& v = byCol ? m.at(j, i) : m.at(i, j);
      k += (wchar_t)(L'0' + v.t);
      k += v.t == Value::Num || v.t == Value::Bool ? Fmt(L"%.17g", v.n) : Lower(v.s);
      k += L'\x1F';
    }
    return k;
  }
  // Index of key in list for XLOOKUP/XMATCH. mode: 0 exact, -1 exact or next smaller, 1 exact or next larger, 2 wildcard.
  int XFind(const Value& key, const std::vector<Value>& list, int mode, int search) {
    int n = (int)list.size(), best = -1;
    bool rev = search < 0;
    for (int k = 0; k < n; k++) {
      int i = rev ? n - 1 - k : k;
      const Value& v = list[i];
      if (mode == 2) { if (key.t == Value::Str ? Matches(v, Value::Text(L"=" + key.s)) : (v.t == key.t && CompareValues(v, key) == 0)) return i; continue; }
      bool sameKind = (v.t == Value::Str) == (key.t == Value::Str) && v.t != Value::Empty && v.t != Value::Err;
      if (!sameKind) continue;
      int cmp = CompareValues(v, key);
      if (cmp == 0) return i;
      if (mode == -1 && cmp < 0 && (best < 0 || CompareValues(v, list[best]) > 0)) best = i;
      if (mode == 1 && cmp > 0 && (best < 0 || CompareValues(v, list[best]) < 0)) best = i;
    }
    return mode == 0 ? -1 : best;
  }

  // Functions that may return arrays (dynamic arrays spill into neighbouring cells).
  Opnd CallO(const std::wstring& f, std::vector<Opnd>& a) {
    auto E = [](const wchar_t* e) { Opnd o; o.v = Value::Error(e); return o; };
    Value err;
    double x;
    if (f == L"SEQUENCE") {
      double rows = 1, cols = 1, start = 1, step = 1;
      if (!NumArg(a, 0, rows, err)) { Opnd o; o.v = err; return o; }
      if (!Omitted(a, 1) && !NumArg(a, 1, cols, err)) { Opnd o; o.v = err; return o; }
      if (!Omitted(a, 2) && !NumArg(a, 2, start, err)) { Opnd o; o.v = err; return o; }
      if (!Omitted(a, 3) && !NumArg(a, 3, step, err)) { Opnd o; o.v = err; return o; }
      int R = (int)rows, C = (int)cols;
      if (R < 1 || C < 1) return E(L"#CALC!");
      if ((long long)R * C > 1000000) return E(L"#NUM!");
      ArrP m = NewArr(R, C);
      for (int i = 0; i < R * C; i++) m->v[i] = Value::Number(start + step * i);
      return FromArr(m);
    }
    if (f == L"TRANSPOSE") {
      if (a.empty()) return E(L"#VALUE!");
      ArrP s = ToArr(a[0]);
      ArrP m = NewArr(s->cols, s->rows);
      for (int i = 0; i < s->rows; i++) for (int j = 0; j < s->cols; j++) m->at(j, i) = s->at(i, j);
      return FromArr(m);
    }
    if (f == L"FILTER") {
      if (a.size() < 2) return E(L"#VALUE!");
      ArrP A = ToArr(a[0]), I = ToArr(a[1]);
      bool byRow;
      if (I->rows == A->rows && I->cols == 1) byRow = true;
      else if (I->cols == A->cols && I->rows == 1) byRow = false;
      else return E(L"#VALUE!");
      std::vector<int> keep;
      int n = byRow ? A->rows : A->cols;
      for (int i = 0; i < n; i++) {
        const Value& v = byRow ? I->at(i, 0) : I->at(0, i);
        if (v.t == Value::Err) { Opnd o; o.v = v; return o; }
        bool b;
        if (!Truthy(v, b)) return E(L"#VALUE!");
        if (b) keep.push_back(i);
      }
      if (keep.empty()) { if (a.size() > 2) return a[2].range ? FromArr(ToArr(a[2])) : a[2]; return E(L"#CALC!"); }
      ArrP m = byRow ? NewArr((int)keep.size(), A->cols) : NewArr(A->rows, (int)keep.size());
      for (size_t k = 0; k < keep.size(); k++)
        if (byRow) for (int j = 0; j < A->cols; j++) m->at((int)k, j) = A->at(keep[k], j);
        else for (int j = 0; j < A->rows; j++) m->at(j, (int)k) = A->at(j, keep[k]);
      return FromArr(m);
    }
    if (f == L"SORT" || f == L"SORTBY") {
      if (a.empty()) return E(L"#VALUE!");
      ArrP A = ToArr(a.front());
      bool byCol = false;
      std::vector<std::pair<ArrP, int>> keys;  // key vectors (as n x 1 or 1 x n arrays) + order
      if (f == L"SORT") {
        double idx = 1, ord = 1, bc = 0;
        if (!Omitted(a, 1) && !NumArg(a, 1, idx, err)) { Opnd o; o.v = err; return o; }
        if (!Omitted(a, 2) && !NumArg(a, 2, ord, err)) { Opnd o; o.v = err; return o; }
        if (!Omitted(a, 3)) { bool b; if (!Truthy(Arg(a, 3), b)) return E(L"#VALUE!"); bc = b; }
        byCol = bc != 0;
        int k = (int)idx - 1;
        if (k < 0 || k >= (byCol ? A->rows : A->cols)) return E(L"#VALUE!");
        ArrP key = byCol ? NewArr(1, A->cols) : NewArr(A->rows, 1);
        for (int i = 0; i < (byCol ? A->cols : A->rows); i++) key->v[i] = byCol ? A->at(k, i) : A->at(i, k);
        keys.push_back({key, ord < 0 ? -1 : 1});
      } else {
        for (size_t i = 1; i < a.size(); i += 2) {
          ArrP key = ToArr(a[i]);
          double ord = 1;
          if (!Omitted(a, i + 1) && !NumArg(a, i + 1, ord, err)) { Opnd o; o.v = err; return o; }
          if (key->cols == 1 && key->rows == A->rows) byCol = false;
          else if (key->rows == 1 && key->cols == A->cols && A->rows > 1) byCol = true;
          else if (!(key->rows == A->rows)) return E(L"#VALUE!");
          keys.push_back({key, ord < 0 ? -1 : 1});
        }
      }
      int n = byCol ? A->cols : A->rows;
      std::vector<int> ord(n);
      for (int i = 0; i < n; i++) ord[i] = i;
      std::stable_sort(ord.begin(), ord.end(), [&](int p1, int p2) {
        for (auto& k : keys) {
          const Value& u = k.first->v[p1];
          const Value& w = k.first->v[p2];
          bool ue = u.t == Value::Empty, we = w.t == Value::Empty;
          if (ue != we) return we;  // blanks last
          int c = SortCmp(u, w) * k.second;
          if (c) return c < 0;
        }
        return false;
      });
      ArrP m = NewArr(A->rows, A->cols);
      for (int i = 0; i < n; i++)
        if (byCol) for (int j = 0; j < A->rows; j++) m->at(j, i) = A->at(j, ord[i]);
        else for (int j = 0; j < A->cols; j++) m->at(i, j) = A->at(ord[i], j);
      return FromArr(m);
    }
    if (f == L"UNIQUE") {
      if (a.empty()) return E(L"#VALUE!");
      ArrP A = ToArr(a[0]);
      bool byCol = false, once = false;
      if (!Omitted(a, 1) && !Truthy(Arg(a, 1), byCol)) return E(L"#VALUE!");
      if (!Omitted(a, 2) && !Truthy(Arg(a, 2), once)) return E(L"#VALUE!");
      int n = byCol ? A->cols : A->rows;
      std::map<std::wstring, int> cnt;
      std::vector<std::wstring> keys(n);
      for (int i = 0; i < n; i++) { keys[i] = RowKey(*A, i, byCol); cnt[keys[i]]++; }
      std::vector<int> keep;
      std::set<std::wstring> seen;
      for (int i = 0; i < n; i++) {
        if (once ? cnt[keys[i]] == 1 : seen.insert(keys[i]).second) keep.push_back(i);
      }
      if (keep.empty()) return E(L"#CALC!");
      ArrP m = byCol ? NewArr(A->rows, (int)keep.size()) : NewArr((int)keep.size(), A->cols);
      for (size_t k = 0; k < keep.size(); k++)
        if (byCol) for (int j = 0; j < A->rows; j++) m->at(j, (int)k) = A->at(j, keep[k]);
        else for (int j = 0; j < A->cols; j++) m->at((int)k, j) = A->at(keep[k], j);
      return FromArr(m);
    }
    if (f == L"XLOOKUP" || f == L"XMATCH") {
      bool xl = f == L"XLOOKUP";
      if (a.size() < (xl ? 3u : 2u)) return E(L"#VALUE!");
      Value key = Arg(a, 0);
      if (key.t == Value::Err) { Opnd o; o.v = key; return o; }
      ArrP L = ToArr(a[1]);
      if (L->rows != 1 && L->cols != 1) return E(L"#VALUE!");
      bool vert = L->cols == 1 && L->rows >= 1 && !(L->rows == 1 && L->cols > 1);
      double mode = 0, search = 1;
      size_t mi = xl ? 4 : 2;
      if (!Omitted(a, mi) && !NumArg(a, mi, mode, err)) { Opnd o; o.v = err; return o; }
      if (!Omitted(a, mi + 1) && !NumArg(a, mi + 1, search, err)) { Opnd o; o.v = err; return o; }
      int idx = XFind(key, L->v, (int)mode, (int)search);
      if (!xl) { Opnd o; o.v = idx < 0 ? Value::Error(L"#N/A") : Value::Number(idx + 1); return o; }
      if (idx < 0) {
        if (!Omitted(a, 3)) return a[3].range ? FromArr(ToArr(a[3])) : a[3];
        return E(L"#N/A");
      }
      ArrP R = ToArr(a[2]);
      if (vert) {
        if (R->rows != L->rows) return E(L"#VALUE!");
        ArrP m = NewArr(1, R->cols);
        for (int j = 0; j < R->cols; j++) m->v[j] = R->at(idx, j);
        return FromArr(m);
      }
      if (R->cols != L->cols) return E(L"#VALUE!");
      ArrP m = NewArr(R->rows, 1);
      for (int j = 0; j < R->rows; j++) m->v[j] = R->at(j, idx);
      return FromArr(m);
    }
    (void)x;
    Opnd o;
    o.v = Call(f, a);
    return o;
  }
};

}  // namespace

void Workbook::Recalc() {
  // Dynamic-array results are rebuilt from scratch; a cell evaluated before the formula that spills
  // into it sees an empty value, so further passes run while spilled ranges keep changing.
  for (auto& sh : sheets) {
    sh.spill.clear();
    for (auto& kv : sh.cells) kv.second.spillRows = kv.second.spillCols = 0;
  }
  for (int pass = 0; pass < 6; pass++) {
    spillChanged = false;
    std::unordered_map<uint64_t, int> state;
    Evaluator ev(*this, state);
    for (int s = 0; s < (int)sheets.size(); s++) {
      std::vector<std::pair<int, int>> fcells;
      for (auto& kv : sheets[s].cells)
        if (kv.second.IsFormula()) fcells.push_back({(int)(kv.first >> 20), (int)(kv.first & 0xFFFFF)});
      std::sort(fcells.begin(), fcells.end());
      for (auto& rc : fcells) ev.CellValue(s, rc.first, rc.second);
    }
    if (!spillChanged) break;
  }
  cfSheet = -1;
}

Value Workbook::Eval(int sheet, const std::wstring& formula) {
  std::unordered_map<uint64_t, int> state;
  Evaluator ev(*this, state);
  ev.sheet = sheet;
  ev.cached = true;
  std::wstring f = formula;
  if (!f.empty() && f[0] == L'=') f = f.substr(1);
  return ev.Run(f.c_str());
}

bool Workbook::RefValues(int sheet, const std::wstring& ref0, std::vector<Value>& out, int* rows, int* cols) {
  out.clear();
  std::wstring ref = Trim(ref0);
  if (!ref.empty() && ref[0] == L'=') ref = ref.substr(1);
  if (!ref.empty() && ref[0] == L'(' && ref.back() == L')') ref = ref.substr(1, ref.size() - 2);
  int sh = sheet;
  size_t bang = ref.rfind(L'!');
  if (bang != std::wstring::npos) {
    std::wstring name = ref.substr(0, bang);
    if (name.size() >= 2 && name[0] == L'\'' && name.back() == L'\'') {
      name = name.substr(1, name.size() - 2);
      size_t k;
      while ((k = name.find(L"''")) != std::wstring::npos) name.erase(k, 1);
    }
    sh = FindSheet(name);
    ref = ref.substr(bang + 1);
  }
  if (sh < 0 || sh >= (int)sheets.size()) return false;
  std::vector<RangeRef> rs;
  if (!ParseSqref(ref, rs) || rs.size() != 1) return false;
  RangeRef r = rs[0];
  int mr, mc;
  if (r.r2 - r.r1 > 100000 || r.c2 - r.c1 > 2000) {
    sheets[sh].UsedRange(mr, mc);
    if (r.r2 - r.r1 > 100000) r.r2 = std::max(r.r1, mr);
    if (r.c2 - r.c1 > 2000) r.c2 = std::max(r.c1, mc);
  }
  for (int i = r.r1; i <= r.r2; i++)
    for (int j = r.c1; j <= r.c2; j++) { const Value* v = sheets[sh].ValueAt(i, j); out.push_back(v ? *v : Value()); }
  if (rows) *rows = r.r2 - r.r1 + 1;
  if (cols) *cols = r.c2 - r.c1 + 1;
  return true;
}

std::wstring Workbook::DisplayText(int sheet, int r, int c) {
  const Sheet& s = sheets[sheet];
  const Value* v = s.ValueAt(r, c);
  if (!v) return L"";
  const Cell* cell = s.Get(r, c);
  return FormatValue(*v, styles[cell ? cell->style : 0].fmt);
}

// ------------------------------------------------------------------ conditional formatting
static bool WildMatch(const std::wstring& s, const std::wstring& pat) {
  // * ? wildcards, ~ escapes; case-insensitive (inputs are lower case)
  size_t i = 0, j = 0, star = std::wstring::npos, mark = 0;
  while (i < s.size()) {
    if (j < pat.size() && pat[j] == L'~' && j + 1 < pat.size()) {
      if (s[i] == pat[j + 1]) { i++; j += 2; continue; }
    } else if (j < pat.size() && (pat[j] == L'?' || pat[j] == s[i])) { i++; j++; continue; }
    else if (j < pat.size() && pat[j] == L'*') { star = j++; mark = i; continue; }
    if (star != std::wstring::npos) { j = star + 1; i = ++mark; continue; }
    return false;
  }
  while (j < pat.size() && pat[j] == L'*') j++;
  return j == pat.size();
}
static bool OpTest(int cmp, int op, int cmp2 = 0) {
  switch (op) {
    case CFO_BETWEEN: return cmp >= 0 && cmp2 <= 0;
    case CFO_NOTBETWEEN: return cmp < 0 || cmp2 > 0;
    case CFO_EQ: return cmp == 0;
    case CFO_NE: return cmp != 0;
    case CFO_GT: return cmp > 0;
    case CFO_LT: return cmp < 0;
    case CFO_GE: return cmp >= 0;
    case CFO_LE: return cmp <= 0;
  }
  return false;
}
static int Cmp3(const Value& a, const Value& b) {
  Value x = a.t == Value::Empty ? Value::Number(0) : a, y = b.t == Value::Empty ? Value::Number(0) : b;
  return Evaluator::CompareValues(x, y);
}
static COLORREF Lerp(COLORREF a, COLORREF b, double t) {
  t = std::max(0.0, std::min(1.0, t));
  return RGB((int)(GetRValue(a) + (GetRValue(b) - GetRValue(a)) * t + 0.5), (int)(GetGValue(a) + (GetGValue(b) - GetGValue(a)) * t + 0.5),
             (int)(GetBValue(a) + (GetBValue(b) - GetBValue(a)) * t + 0.5));
}

void Workbook::PrepareCf(int sheet) {
  Sheet& s = sheets[sheet];
  cfCache.assign(s.condFmts.size(), CfCache());
  int mr, mc;
  s.UsedRange(mr, mc);
  for (size_t i = 0; i < s.condFmts.size(); i++) {
    const CfRule& rule = s.condFmts[i];
    CfCache& cc = cfCache[i];
    if (rule.type != CFR_DUP && rule.type != CFR_UNIQUE && rule.type != CFR_TOP && rule.type != CFR_AVERAGE && rule.type != CFR_SCALE && rule.type != CFR_BAR) continue;
    std::vector<double> nums;
    for (auto& rg : rule.ranges) {
      int r2 = std::min(rg.r2, mr), c2 = std::min(rg.c2, mc);
      for (int r = rg.r1; r <= r2; r++)
        for (int c = rg.c1; c <= c2; c++) {
          const Value* v = s.ValueAt(r, c);
          if (!v) continue;
          if (v->t == Value::Num) nums.push_back(v->n);
          if (rule.type == CFR_DUP || rule.type == CFR_UNIQUE) { std::wstring t = Lower(DisplayText(sheet, r, c)); if (!t.empty()) cc.counts[t]++; }
        }
    }
    cc.ok = !nums.empty();
    if (nums.empty()) continue;
    std::sort(nums.begin(), nums.end());
    cc.mn = nums.front();
    cc.mx = nums.back();
    double sum = 0;
    for (double d : nums) sum += d;
    cc.avg = sum / nums.size();
    if (rule.type == CFR_TOP) {
      int n = rule.percent ? std::max(1, (int)floor(nums.size() * rule.rank / 100.0)) : std::max(1, rule.rank);
      n = std::min<int>(n, (int)nums.size());
      cc.thr = rule.bottom ? nums[n - 1] : nums[nums.size() - n];
    }
    if (rule.type == CFR_SCALE || rule.type == CFR_BAR) {
      auto point = [&](int k) {
        double v = rule.vv[k];
        switch (rule.vt[k]) {
          case 0: return cc.mn;
          case 1: return cc.mx;
          case 2: return v;
          case 3: return cc.mn + (cc.mx - cc.mn) * v / 100.0;
          case 4: {
            double pos = (nums.size() - 1) * std::max(0.0, std::min(100.0, v)) / 100.0;
            size_t lo = (size_t)floor(pos), hi = std::min(nums.size() - 1, lo + 1);
            return nums[lo] + (nums[hi] - nums[lo]) * (pos - lo);
          }
        }
        return cc.mn;
      };
      int last = rule.type == CFR_BAR ? 1 : rule.points - 1;
      double p0 = point(0), p2 = point(last), p1 = rule.points == 3 && rule.type == CFR_SCALE ? point(1) : (p0 + p2) / 2;
      cc.mn = p0; cc.thr = p1; cc.mx = p2;
    }
  }
  cfSheet = sheet;
}

bool Workbook::EvalCf(int sheet, int r, int c, CfResult& out) {
  Sheet& s = sheets[sheet];
  out = CfResult();
  if (s.condFmts.empty()) return false;
  if (cfSheet != sheet || cfCache.size() != s.condFmts.size()) PrepareCf(sheet);
  std::vector<int> order;
  for (size_t i = 0; i < s.condFmts.size(); i++)
    for (auto& rg : s.condFmts[i].ranges) if (rg.Has(r, c)) { order.push_back((int)i); break; }
  if (order.empty()) return false;
  std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return s.condFmts[a].priority < s.condFmts[b].priority; });
  const Value* pv = s.ValueAt(r, c);
  Value v = pv ? *pv : Value();
  bool any = false;
  for (int idx : order) {
    const CfRule& rule = s.condFmts[idx];
    const CfCache& cc = cfCache[idx];
    int dr = r - rule.ranges[0].r1, dc = c - rule.ranges[0].c1;
    bool match = false;
    switch (rule.type) {
      case CFR_CELL: {
        if (v.t == Value::Err) break;
        Value a = Eval(sheet, ShiftFormula(rule.f1, dr, dc));
        if (a.t == Value::Err) break;
        int cmp = Cmp3(v, a), cmp2 = 0;
        if (rule.op == CFO_BETWEEN || rule.op == CFO_NOTBETWEEN) {
          Value b = Eval(sheet, ShiftFormula(rule.f2, dr, dc));
          if (b.t == Value::Err) break;
          if (Cmp3(a, b) > 0) { int t1 = Cmp3(v, b), t2 = Cmp3(v, a); cmp = t1; cmp2 = t2; }  // reversed bounds
          else cmp2 = Cmp3(v, b);
        }
        match = OpTest(cmp, rule.op, cmp2);
        break;
      }
      case CFR_TEXT: {
        std::wstring t = Lower(DisplayText(sheet, r, c)), n = Lower(rule.f1);
        size_t k = t.find(n);
        if (rule.op == 0) match = k != std::wstring::npos;
        else if (rule.op == 1) match = k == std::wstring::npos;
        else if (rule.op == 2) match = t.compare(0, n.size(), n) == 0;
        else match = t.size() >= n.size() && t.compare(t.size() - n.size(), n.size(), n) == 0;
        break;
      }
      case CFR_DUP: case CFR_UNIQUE: {
        std::wstring t = Lower(DisplayText(sheet, r, c));
        if (t.empty()) break;
        auto it = cc.counts.find(t);
        int n = it == cc.counts.end() ? 0 : it->second;
        match = rule.type == CFR_DUP ? n > 1 : n == 1;
        break;
      }
      case CFR_TOP: if (v.t == Value::Num && cc.ok) match = rule.bottom ? v.n <= cc.thr : v.n >= cc.thr; break;
      case CFR_AVERAGE: if (v.t == Value::Num && cc.ok) match = rule.bottom ? v.n < cc.avg : v.n > cc.avg; break;
      case CFR_BLANK: case CFR_NOTBLANK: {
        bool blank = v.t == Value::Empty || (v.t == Value::Str && Trim(v.s).empty());
        match = rule.type == CFR_BLANK ? blank : !blank;
        break;
      }
      case CFR_EXPR: {
        Value e = Eval(sheet, ShiftFormula(rule.f1, dr, dc));
        match = (e.t == Value::Num || e.t == Value::Bool) && e.n != 0;
        if (e.t == Value::Str) { std::wstring l = Lower(e.s); match = l == L"true"; }
        break;
      }
      case CFR_SCALE: {
        if (v.t != Value::Num || !cc.ok || out.scaleColor >= 0) break;
        double x = v.n;
        COLORREF col;
        if (rule.points == 3) {
          if (x <= cc.thr) col = Lerp(rule.colors[0], rule.colors[1], cc.thr > cc.mn ? (x - cc.mn) / (cc.thr - cc.mn) : 1);
          else col = Lerp(rule.colors[1], rule.colors[2], cc.mx > cc.thr ? (x - cc.thr) / (cc.mx - cc.thr) : 1);
        } else col = Lerp(rule.colors[0], rule.colors[rule.points == 2 ? 1 : 2], cc.mx > cc.mn ? (x - cc.mn) / (cc.mx - cc.mn) : 1);
        out.scaleColor = (int)col;
        any = true;
        break;
      }
      case CFR_BAR: {
        if (v.t != Value::Num || !cc.ok || out.bar >= 0) break;
        double f = cc.mx > cc.mn ? (v.n - cc.mn) / (cc.mx - cc.mn) : 1;
        out.bar = std::max(0.1, std::min(1.0, f)) ;
        out.barColor = rule.colors[0];
        any = true;
        break;
      }
    }
    if (!match) continue;
    any = true;
    CfStyle& o = out.style;
    const CfStyle& st = rule.style;
    if (o.fill < 0) o.fill = st.fill;
    if (o.color < 0) o.color = st.color;
    o.b = o.b || st.b;
    o.i = o.i || st.i;
    o.u = o.u || st.u;
    o.strike = o.strike || st.strike;
    if (rule.stopIfTrue) break;
  }
  return any;
}

// ------------------------------------------------------------------ data validation
bool Workbook::ListItems(int sheet, const Validation& dv, std::vector<std::wstring>& items) {
  items.clear();
  std::wstring f = Trim(dv.f1);
  if (!f.empty() && f[0] == L'=') f = f.substr(1);
  if (f.size() >= 2 && f[0] == L'"' && f.back() == L'"') {
    std::wstring body = f.substr(1, f.size() - 2), cur;
    for (wchar_t ch : body) { if (ch == L',') { items.push_back(Trim(cur)); cur.clear(); } else cur += ch; }
    items.push_back(Trim(cur));
    return true;
  }
  std::vector<Value> vals;
  int rows = 0, cols = 0;
  if (RefValues(sheet, f, vals, &rows, &cols)) {
    for (auto& v : vals) { std::wstring t = v.t == Value::Num ? FormatValue(v, L"General") : v.t == Value::Empty ? L"" : FormatValue(v, L"General"); if (!t.empty()) items.push_back(t); }
    return true;
  }
  return false;
}

bool Workbook::CheckValidation(int sheet, int r, int c, const std::wstring& input, std::wstring* msg) {
  Sheet& s = sheets[sheet];
  const Validation* dv = s.ValidationAt(r, c);
  if (!dv || dv->type == DV_ANY || input.empty() || input[0] == L'=') return true;
  auto fail = [&]() {
    if (msg) *msg = dv->error.empty() ? std::wstring(tr(L"The value doesn't match the data validation restrictions defined for this cell.", L"此值与此单元格定义的数据验证限制不匹配。")) : dv->error;
    return false;
  };
  std::wstring text = input[0] == L'\'' ? input.substr(1) : input;
  double d = 0;
  std::wstring hint;
  bool isNum = input[0] != L'\'' && ParseNumber(text, d, &hint);
  if (!isNum && (dv->type == DV_DATE || dv->type == DV_TIME)) isNum = ParseDateText(text, d);
  auto bound = [&](const std::wstring& f, double& out) -> bool {
    if (f.empty()) return false;
    Value b = Eval(sheet, f);
    if (b.t == Value::Num) { out = b.n; return true; }
    if (b.t == Value::Str) return ParseNumber(b.s, out) || ParseDateText(b.s, out);
    return false;
  };
  auto test = [&](double x) {
    double a = 0, b = 0;
    if (!bound(dv->f1, a)) return true;
    bool two = dv->op == CFO_BETWEEN || dv->op == CFO_NOTBETWEEN;
    if (two && !bound(dv->f2, b)) return true;
    if (two && a > b) std::swap(a, b);
    int c1 = x < a ? -1 : x > a ? 1 : 0, c2 = x < b ? -1 : x > b ? 1 : 0;
    return OpTest(c1, dv->op, c2);
  };
  switch (dv->type) {
    case DV_WHOLE: if (!isNum || floor(d) != d || !test(d)) return fail(); break;
    case DV_DECIMAL: case DV_DATE: case DV_TIME: if (!isNum || !test(dv->type == DV_TIME ? d - floor(d) : d)) return fail(); break;
    case DV_TEXTLEN: if (!test((double)text.size())) return fail(); break;
    case DV_LIST: {
      std::vector<std::wstring> items;
      if (!ListItems(sheet, *dv, items)) return true;
      std::wstring l = Lower(text);
      bool found = false;
      for (auto& it : items) if (Lower(it) == l) found = true;
      if (!found && isNum) for (auto& it : items) { double x; if (ParseNumber(it, x) && x == d) found = true; }
      if (!found) return fail();
      break;
    }
    case DV_CUSTOM: {
      Cell saved;
      Cell* cell = s.Get(r, c);
      bool existed = cell != nullptr;
      if (existed) saved = *cell;
      Cell& t = s.At(r, c);
      t.input = input;
      t.v = isNum ? Value::Number(d) : Value::Text(text);
      const RangeRef& r0 = dv->ranges[0];
      Value e = Eval(sheet, ShiftFormula(dv->f1, r - r0.r1, c - r0.c1));
      if (existed) s.cells[CellKey(r, c)] = saved; else s.cells.erase(CellKey(r, c));
      if (!((e.t == Value::Num || e.t == Value::Bool) && e.n != 0)) return fail();
      break;
    }
    default: break;
  }
  return true;
}

// ------------------------------------------------------------------ AutoFilter
static bool FilterCond(const Value* v, const std::wstring& text, int op, const std::wstring& crit) {
  if (op < 0) return true;
  double cn, vn = 0;
  bool critNum = ParseNumber(crit, cn);
  bool cellNum = v && (v->t == Value::Num);
  if (cellNum) vn = v->n;
  if (critNum && cellNum) {
    int cmp = vn < cn ? -1 : vn > cn ? 1 : 0;
    return OpTest(cmp, op);
  }
  std::wstring t = Lower(text), c = Lower(crit);
  if (op == CFO_EQ || op == CFO_NE) {
    bool eq = c.find_first_of(L"*?") != std::wstring::npos ? WildMatch(t, c) : t == c;
    return op == CFO_EQ ? eq : !eq;
  }
  if (critNum != cellNum && !t.empty()) return false;
  int cmp = t < c ? -1 : t > c ? 1 : 0;
  return OpTest(cmp, op);
}

bool Workbook::RowPassesFilter(int sheet, int r, int skipCol) {
  Sheet& s = sheets[sheet];
  const AutoFilter& af = s.filter;
  for (auto& fc : af.cols) {
    if (fc.kind == 0 || fc.col == skipCol) continue;
    int c = af.ref.c1 + fc.col;
    const Value* v = s.ValueAt(r, c);
    std::wstring text = DisplayText(sheet, r, c);
    if (fc.kind == 1) {
      if (Trim(text).empty()) { if (!fc.blanks) return false; continue; }
      std::wstring l = Lower(text);
      bool found = false;
      for (auto& x : fc.values) if (Lower(x) == l) { found = true; break; }
      if (!found) return false;
    } else {
      bool a = FilterCond(v, text, fc.op1, fc.v1);
      bool ok = a;
      if (fc.op2 >= 0) { bool b = FilterCond(v, text, fc.op2, fc.v2); ok = fc.andOp ? a && b : a || b; }
      if (!ok) return false;
    }
  }
  return true;
}

void Workbook::ApplyFilter(int sheet) {
  Sheet& s = sheets[sheet];
  if (!s.filter.on) return;
  for (int r = s.filter.ref.r1 + 1; r <= s.filter.ref.r2; r++) {
    if (RowPassesFilter(sheet, r)) s.hidRows.erase(r);
    else s.hidRows.insert(r);
  }
}

// ------------------------------------------------------------------ sheet geometry / lookups
const Value* Sheet::ValueAt(int r, int c) const {
  const Cell* cell = Get(r, c);
  if (cell && !cell->input.empty()) return &cell->v;
  if (!spill.empty()) { auto it = spill.find(CellKey(r, c)); if (it != spill.end()) return &it->second; }
  return cell && cell->v.t != Value::Empty ? &cell->v : nullptr;
}
const Validation* Sheet::ValidationAt(int r, int c) const {
  for (auto& v : validations)
    for (auto& rg : v.ranges) if (rg.Has(r, c)) return &v;
  return nullptr;
}
long long Sheet::ColPos(int c) const {
  long long x = (long long)c * defColW;
  for (auto& kv : colW) if (kv.first < c) x += kv.second - defColW;
  for (int h : hidCols) if (h < c) { auto it = colW.find(h); x -= it == colW.end() ? defColW : it->second; }
  return x;
}
long long Sheet::RowPos(int r) const {
  long long y = (long long)r * defRowH;
  for (auto& kv : rowH) if (kv.first < r) y += kv.second - defRowH;
  for (int h : hidRows) if (h < r) { auto it = rowH.find(h); y -= it == rowH.end() ? defRowH : it->second; }
  return y;
}
void Sheet::SetChartPos(Chart& ch, long long x, long long y) const {
  x = std::max(0LL, x);
  y = std::max(0LL, y);
  int c = 0;
  long long cx = 0;
  while (c < kMaxCols - 1 && cx + ColW(c) <= x) { cx += ColW(c); c++; }
  int r = 0;
  long long cy = 0;
  while (r < kMaxRows - 1 && cy + RowH(r) <= y) { cy += RowH(r); r++; }
  ch.col = c; ch.dx = (int)(x - cx);
  ch.row = r; ch.dy = (int)(y - cy);
}

// ------------------------------------------------------------------ ranges / file formula form
std::wstring RangeText(const RangeRef& r, bool abs) {
  std::wstring d = abs ? L"$" : L"";
  bool wholeCols = r.r1 == 0 && r.r2 >= kMaxRows - 1, wholeRows = r.c1 == 0 && r.c2 >= kMaxCols - 1;
  if (wholeCols && !wholeRows) return d + ColName(r.c1) + L":" + d + ColName(r.c2);
  if (wholeRows && !wholeCols) return d + std::to_wstring(r.r1 + 1) + L":" + d + std::to_wstring(r.r2 + 1);
  std::wstring a = d + ColName(r.c1) + d + std::to_wstring(r.r1 + 1);
  if (r.r1 == r.r2 && r.c1 == r.c2) return a;
  return a + L":" + d + ColName(r.c2) + d + std::to_wstring(r.r2 + 1);
}
std::wstring SqrefText(const std::vector<RangeRef>& rs) {
  std::wstring s;
  for (auto& r : rs) { if (!s.empty()) s += L' '; s += RangeText(r); }
  return s;
}
bool ParseSqref(const std::wstring& s, std::vector<RangeRef>& out) {
  out.clear();
  std::wstring tok;
  auto one = [&](std::wstring t) -> bool {
    std::wstring u;
    for (wchar_t ch : t) if (ch != L'$') u += (wchar_t)towupper(ch);
    if (u.empty()) return true;
    RangeRef r;
    if (ParseRange(u, r.r1, r.c1, r.r2, r.c2)) { out.push_back(r); return true; }
    size_t k = u.find(L':');
    if (k == std::wstring::npos) return false;
    std::wstring a = u.substr(0, k), b = u.substr(k + 1);
    auto allDigits = [](const std::wstring& x) { if (x.empty()) return false; for (wchar_t ch : x) if (!iswdigit(ch)) return false; return true; };
    auto allAlpha = [](const std::wstring& x) { if (x.empty() || x.size() > 3) return false; for (wchar_t ch : x) if (ch < L'A' || ch > L'Z') return false; return true; };
    if (allDigits(a) && allDigits(b)) {
      r.r1 = _wtoi(a.c_str()) - 1; r.r2 = _wtoi(b.c_str()) - 1; r.c1 = 0; r.c2 = kMaxCols - 1;
      if (r.r1 < 0 || r.r2 < 0) return false;
      if (r.r1 > r.r2) std::swap(r.r1, r.r2);
      out.push_back(r);
      return true;
    }
    if (allAlpha(a) && allAlpha(b)) {
      int t1, t2, rr;
      if (!ParseCellRef(a + L"1", rr, t1) || !ParseCellRef(b + L"1", rr, t2)) return false;
      r.c1 = std::min(t1, t2); r.c2 = std::max(t1, t2); r.r1 = 0; r.r2 = kMaxRows - 1;
      out.push_back(r);
      return true;
    }
    return false;
  };
  for (wchar_t ch : s) {
    if (ch == L' ' || ch == L',') { if (!one(tok)) return false; tok.clear(); }
    else tok += ch;
  }
  if (!one(tok)) return false;
  return !out.empty();
}

std::wstring FormulaFromFile(const std::wstring& f) {
  std::wstring out;
  for (size_t i = 0; i < f.size();) {
    if (f[i] == L'"') {
      size_t e = i + 1;
      while (e < f.size()) { if (f[e] == L'"') { if (e + 1 < f.size() && f[e + 1] == L'"') { e += 2; continue; } break; } e++; }
      out += f.substr(i, e - i + 1);
      i = e + 1;
      continue;
    }
    bool cut = false;
    for (const wchar_t* pre : {L"_xlfn.", L"_xlws.", L"_xlpm."})
      if (f.size() - i >= 6 && Lower(f.substr(i, 6)) == pre && (i == 0 || !(iswalnum(f[i - 1]) || f[i - 1] == L'_'))) { i += 6; cut = true; break; }
    if (cut) { while (i < f.size() && f.size() - i >= 6 && Lower(f.substr(i, 6)) == L"_xlws.") i += 6; continue; }
    out += f[i++];
  }
  return out;
}

std::wstring FormulaToFile(const std::wstring& f) {
  static const wchar_t* xlfn[] = {L"XLOOKUP", L"XMATCH", L"UNIQUE", L"SEQUENCE", L"SORTBY", L"IFS", L"SWITCH", L"MAXIFS", L"MINIFS", L"CONCAT",
                                  L"TEXTJOIN", L"IFNA", L"LET", L"TEXTBEFORE", L"TEXTAFTER", L"STDEV.S", L"STDEV.P", L"VAR.S", L"VAR.P", L"RANK.EQ",
                                  L"CEILING.MATH", L"FLOOR.MATH", L"CEILING.PRECISE", L"FLOOR.PRECISE", L"DAYS", L"UNICHAR", L"UNICODE", L"XOR"};
  // LET parameter names get the _xlpm. prefix: collect them first
  std::set<std::wstring> params;
  {
    std::wstring U;
    for (wchar_t ch : f) U += (wchar_t)towupper(ch);
    for (size_t k = U.find(L"LET("); k != std::wstring::npos; k = U.find(L"LET(", k + 4)) {
      if (k > 0 && (iswalnum(U[k - 1]) || U[k - 1] == L'_' || U[k - 1] == L'.')) continue;
      size_t i = k + 4;
      int depth = 0, argi = 0;
      std::wstring cur;
      bool inq = false;
      std::vector<std::wstring> args;
      for (; i < U.size(); i++) {
        wchar_t ch = U[i];
        if (ch == L'"') inq = !inq;
        if (!inq) {
          if (ch == L'(' || ch == L'{') depth++;
          else if (ch == L')' || ch == L'}') { if (depth == 0) break; depth--; }
          else if (ch == L',' && depth == 0) { args.push_back(Trim(cur)); cur.clear(); argi++; continue; }
        }
        cur += ch;
      }
      args.push_back(Trim(cur));
      for (size_t j = 0; j + 1 < args.size(); j += 2) params.insert(args[j]);
    }
  }
  std::wstring out;
  for (size_t i = 0; i < f.size();) {
    wchar_t ch = f[i];
    if (ch == L'"') {
      size_t e = i + 1;
      while (e < f.size()) { if (f[e] == L'"') { if (e + 1 < f.size() && f[e + 1] == L'"') { e += 2; continue; } break; } e++; }
      out += f.substr(i, e - i + 1);
      i = e + 1;
      continue;
    }
    if (ch == L'\'') { size_t e = f.find(L'\'', i + 1); if (e == std::wstring::npos) e = f.size() - 1; out += f.substr(i, e - i + 1); i = e + 1; continue; }
    bool prevOk = i == 0 || !(iswalnum(f[i - 1]) || f[i - 1] == L'_' || f[i - 1] == L'.' || f[i - 1] == L'$');
    if (prevOk && (iswalpha(ch) || ch == L'_' || ch > 0x7F)) {
      size_t e = i;
      while (e < f.size() && (iswalnum(f[e]) || f[e] == L'_' || f[e] == L'.' || f[e] > 0x7F)) e++;
      std::wstring word = f.substr(i, e - i), U;
      for (wchar_t c2 : word) U += (wchar_t)towupper(c2);
      size_t q = e;
      while (q < f.size() && f[q] == L' ') q++;
      bool call = q < f.size() && f[q] == L'(';
      bool sheetRef = e < f.size() && f[e] == L'!';
      if (call && U.rfind(L"_XL", 0) != 0) {
        if (U == L"SORT" || U == L"FILTER") out += L"_xlfn._xlws.";
        else for (auto n : xlfn) if (U == n) { out += L"_xlfn."; break; }
      } else if (!call && !sheetRef && params.count(U)) out += L"_xlpm.";
      out += word;
      i = e;
      continue;
    }
    out += ch;
    i++;
  }
  return out;
}

std::wstring QuoteSheetName(const std::wstring& n) {
  bool plain = !n.empty() && !iswdigit(n[0]);
  for (wchar_t ch : n) if (!(iswalnum(ch) || ch == L'_' || ch == L'.' || ch > 0x7F)) plain = false;
  int r, c;
  if (ParseCellRef(n, r, c)) plain = false;
  if (plain) return n;
  std::wstring q = L"'";
  for (wchar_t ch : n) { if (ch == L'\'') q += L"''"; else q += ch; }
  return q + L"'";
}

// ------------------------------------------------------------------ date text
bool ParseDateText(const std::wstring& s0, double& serial) {
  std::wstring s = Trim(s0);
  if (s.empty()) return false;
  static const wchar_t* mon[] = {L"jan", L"feb", L"mar", L"apr", L"may", L"jun", L"jul", L"aug", L"sep", L"oct", L"nov", L"dec"};
  // tokens: numbers, words, separators
  std::vector<std::wstring> tok;
  std::wstring cur;
  int kind = 0;  // 1 digits, 2 letters
  bool pm = false, am = false, hasTime = false;
  double timeFrac = 0;
  for (size_t i = 0; i <= s.size(); i++) {
    wchar_t ch = i < s.size() ? s[i] : L' ';
    int k = iswdigit(ch) ? 1 : (iswalpha(ch) && ch < 0x2E80) ? 2 : 0;
    if (k != kind || k == 0) { if (!cur.empty()) tok.push_back(cur); cur.clear(); }
    if (k) cur += ch;
    else if (ch == L':' ) tok.push_back(L":");
    kind = k;
  }
  // time part: n : n [: n] [am/pm]
  std::vector<std::wstring> dt;
  for (size_t i = 0; i < tok.size(); i++) {
    if (i + 2 < tok.size() && tok[i + 1] == L":" && iswdigit(tok[i][0]) && iswdigit(tok[i + 2][0])) {
      int h = _wtoi(tok[i].c_str()), m = _wtoi(tok[i + 2].c_str()), sec = 0;
      i += 2;
      if (i + 2 < tok.size() && tok[i + 1] == L":" && iswdigit(tok[i + 2][0])) { sec = _wtoi(tok[i + 2].c_str()); i += 2; }
      if (i + 1 < tok.size()) { std::wstring l = Lower(tok[i + 1]); if (l == L"pm" || l == L"am") { pm = l == L"pm"; am = l == L"am"; i++; } }
      if (am || pm) { if (h < 1 || h > 12) return false; h = h % 12 + (pm ? 12 : 0); }
      if (h > 23 || m > 59 || sec > 59) return false;
      timeFrac = (h * 3600 + m * 60 + sec) / 86400.0;
      hasTime = true;
      continue;
    }
    if (tok[i] == L":") return false;
    dt.push_back(tok[i]);
  }
  // the separators were dropped: inspect the original for 年月日 or ISO order
  double date = 0;
  bool hasDate = false;
  std::vector<int> nums;
  int month = 0;
  for (auto& t : dt) {
    if (iswdigit(t[0])) nums.push_back(_wtoi(t.c_str()));
    else {
      std::wstring l = Lower(t);
      int found = 0;
      for (int m = 0; m < 12; m++) if (l.size() >= 3 && l.compare(0, 3, mon[m]) == 0) found = m + 1;
      if (found) month = found;
      else if (l == L"t") continue;
      else if (t.find_first_of(L"\u5E74\u6708\u65E5") != std::wstring::npos || l.empty()) continue;
      else return false;
    }
  }
  SYSTEMTIME st;
  GetLocalTime(&st);
  if (month) {
    int d = 0, y = st.wYear;
    if (nums.size() == 2) {
      if (nums[0] > 31) { y = nums[0]; d = nums[1]; } else { d = nums[0]; y = nums[1]; }
    } else if (nums.size() == 1) d = nums[0];
    else return false;
    if (y < 100) y += y < 30 ? 2000 : 1900;
    if (d < 1 || d > 31) return false;
    date = DateSerial(y, month, d);
    hasDate = true;
  } else if (nums.size() == 3) {
    int y, m, d;
    if (nums[0] > 31) { y = nums[0]; m = nums[1]; d = nums[2]; }  // y-m-d
    else { m = nums[0]; d = nums[1]; y = nums[2]; if (m > 12 && d <= 12) std::swap(m, d); }  // m/d/y (d/m/y when unambiguous)
    if (y < 100) y += y < 30 ? 2000 : 1900;
    if (m < 1 || m > 12 || d < 1 || d > 31 || y < 1900 || y > 9999) return false;
    date = DateSerial(y, m, d);
    hasDate = true;
  } else if (nums.size() == 2 && s.find_first_of(L"/-") != std::wstring::npos) {
    int m = nums.front(), d = nums.at(1);
    if (m > 12 || d > 31 || m < 1 || d < 1) return false;
    date = DateSerial(st.wYear, m, d);
    hasDate = true;
  } else if (!nums.empty()) return false;
  if (!hasDate && !hasTime) return false;
  serial = date + timeFrac;
  return true;
}

void Workbook::SetInput(int sh, int r, int c, const std::wstring& input) {
  Sheet& s = sheets[sh];
  if (input.empty()) {
    Cell* cell = s.Get(r, c);
    if (cell) {
      if (cell->style == 0) s.cells.erase(CellKey(r, c));
      else { cell->input.clear(); cell->v = Value(); }
    }
    return;
  }
  Cell& cell = s.At(r, c);
  cell.input = input;
  if (input[0] == L'=' && input.size() > 1) { cell.v = Value(); return; }
  if (input[0] == L'\'') { cell.v = Value::Text(input.substr(1)); return; }
  double d;
  std::wstring hint;
  if (ParseNumber(input, d, &hint)) {
    cell.v = Value::Number(d);
    if (!hint.empty() && styles[cell.style].fmt == L"General") {
      CellStyle st = styles[cell.style];
      st.fmt = hint;
      cell.style = StyleIndex(st);
    }
    return;
  }
  std::wstring l = Lower(input);
  if (l == L"true" || l == L"false") { cell.v = Value::Boolean(l == L"true"); cell.input = l == L"true" ? L"TRUE" : L"FALSE"; return; }
  cell.v = Value::Text(input);
}

// ------------------------------------------------------------------ reference rewriting
static std::wstring RewriteRefs(const std::wstring& f, const std::function<std::wstring(int r, int c, bool ar, bool ac)>& fn) {
  std::wstring out;
  size_t i = 0;
  while (i < f.size()) {
    wchar_t ch = f[i];
    if (ch == L'"') {
      size_t e = i + 1;
      while (e < f.size()) { if (f[e] == L'"') { if (e + 1 < f.size() && f[e + 1] == L'"') { e += 2; continue; } break; } e++; }
      out += f.substr(i, e - i + 1);
      i = e + 1;
      continue;
    }
    if (ch == L'\'') {  // quoted sheet name
      size_t e = f.find(L'\'', i + 1);
      if (e == std::wstring::npos) e = f.size() - 1;
      out += f.substr(i, e - i + 1);
      i = e + 1;
      continue;
    }
    bool prevOk = i == 0 || !(iswalnum(f[i - 1]) || f[i - 1] == L'_' || f[i - 1] == L'.');
    if (prevOk && (ch == L'$' || iswalpha(ch))) {
      size_t j = i;
      bool ac = false, ar = false;
      if (f[j] == L'$') { ac = true; j++; }
      size_t cs = j;
      while (j < f.size() && iswalpha(f[j]) && j - cs < 4) j++;
      size_t cl = j - cs;
      if (cl >= 1 && cl <= 3 && j < f.size()) {
        size_t k = j;
        if (f[k] == L'$') { ar = true; k++; }
        size_t rs = k;
        while (k < f.size() && iswdigit(f[k])) k++;
        bool endOk = k >= f.size() || !(iswalnum(f.at(k)) || f[k] == L'(' || f[k] == L'_' || f[k] == L'!');
        if (k > rs && endOk) {
          int r, c;
          if (ParseCellRef(f.substr(cs, cl) + f.substr(rs, k - rs), r, c)) {
            out += fn(r, c, ar, ac);
            i = k;
            continue;
          }
        }
      }
      // identifier: copy whole word
      size_t e = i;
      if (f[e] == L'$') e++;
      while (e < f.size() && (iswalnum(f[e]) || f[e] == L'_' || f[e] == L'.')) e++;
      out += f.substr(i, e - i);
      i = e;
      continue;
    }
    out += ch;
    i++;
  }
  return out;
}

static std::wstring RefText(int r, int c, bool ar, bool ac) {
  if (r < 0 || c < 0 || r >= kMaxRows || c >= kMaxCols) return L"#REF!";
  return (ac ? L"$" : L"") + ColName(c) + (ar ? L"$" : L"") + std::to_wstring(r + 1);
}

std::wstring ShiftFormula(const std::wstring& f, int dr, int dc) {
  return RewriteRefs(f, [&](int r, int c, bool ar, bool ac) { return RefText(ar ? r : r + dr, ac ? c : c + dc, ar, ac); });
}

std::wstring AdjustFormula(const std::wstring& f, bool rows, int at, int n) {
  return RewriteRefs(f, [&](int r, int c, bool ar, bool ac) {
    int& x = rows ? r : c;
    if (n < 0 && x >= at && x < at - n) return std::wstring(L"#REF!");
    if (x >= at) x += n;
    return RefText(r, c, ar, ac);
  });
}

}  // namespace qcsd
