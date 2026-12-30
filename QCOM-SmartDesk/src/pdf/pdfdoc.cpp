// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// PDF object model: parser, editor operations and writer (see pdfdoc.h).
#include "pdfdoc.h"
#include "pdfcrypt.h"
#include "../common/zip.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <functional>
#include <random>

namespace qcsd::pdf {

// ------------------------------------------------------------------ objects

P Obj::Get(const std::string& k) const {
  for (auto& kv : d) if (kv.first == k) return kv.second;
  return nullptr;
}
void Obj::Set(const std::string& k, P v) {
  for (auto& kv : d) if (kv.first == k) { kv.second = std::move(v); return; }
  d.push_back({k, std::move(v)});
}
void Obj::Erase(const std::string& k) {
  d.erase(std::remove_if(d.begin(), d.end(), [&](auto& kv) { return kv.first == k; }), d.end());
}

P MakeNull() { return std::make_shared<Obj>(); }
P MakeBool(bool v) { auto o = std::make_shared<Obj>(); o->t = T::Bool; o->b = v; return o; }
P MakeInt(long long v) { auto o = std::make_shared<Obj>(); o->t = T::Num; o->n = (double)v; o->isInt = true; return o; }
P MakeReal(double v) { auto o = std::make_shared<Obj>(); o->t = T::Num; o->n = v; return o; }
P MakeName(const std::string& s) { auto o = std::make_shared<Obj>(); o->t = T::Name; o->s = s; return o; }
P MakeStr(const std::string& s, bool hex) { auto o = std::make_shared<Obj>(); o->t = T::Str; o->s = s; o->hex = hex; return o; }
P MakeArr(std::vector<P> items) { auto o = std::make_shared<Obj>(); o->t = T::Array; o->a = std::move(items); return o; }
P MakeDict() { auto o = std::make_shared<Obj>(); o->t = T::Dict; return o; }
P MakeRef(int num, int gen) { auto o = std::make_shared<Obj>(); o->t = T::Ref; o->num = num; o->gen = gen; return o; }
P MakeStream(const std::string& data) { auto o = std::make_shared<Obj>(); o->t = T::Stream; o->data = data; return o; }
P Clone(const P& o) { return o ? std::make_shared<Obj>(*o) : nullptr; }

static uint32_t Adler32(const uint8_t* p, size_t n) {
  uint32_t a = 1, b = 0;
  for (size_t i = 0; i < n; i++) { a = (a + p[i]) % 65521; b = (b + a) % 65521; }
  return (b << 16) | a;
}

P MakeFlateStream(const std::string& data) {
  std::vector<uint8_t> z = Deflate((const uint8_t*)data.data(), data.size());
  std::string s = "\x78\x9C";
  s.append((const char*)z.data(), z.size());
  uint32_t ad = Adler32((const uint8_t*)data.data(), data.size());
  for (int i = 3; i >= 0; i--) s += (char)((ad >> (i * 8)) & 0xFF);
  P o = MakeStream(s);
  o->Set("Filter", MakeName("FlateDecode"));
  return o;
}

std::string Num(double v, int prec) {
  if (!std::isfinite(v)) return "0";
  double r = std::round(v);
  if (std::fabs(v - r) < 0.5 * std::pow(10.0, -prec) && std::fabs(r) < 1e15) return std::to_string((long long)r);
  char b[64];
  snprintf(b, sizeof(b), "%.*f", prec, v);
  std::string s = b;
  while (!s.empty() && s.back() == '0') s.pop_back();
  if (!s.empty() && s.back() == '.') s.pop_back();
  if (s == "-0") s = "0";
  return s;
}

std::string Utf16BeText(const std::wstring& s) {
  std::string o = "\xFE\xFF";
  for (wchar_t c : s) { o += (char)((c >> 8) & 0xFF); o += (char)(c & 0xFF); }
  return o;
}

// ------------------------------------------------------------------ lexer

namespace {

inline bool IsWs(unsigned char c) { return c == 0 || c == 9 || c == 10 || c == 12 || c == 13 || c == 32; }
inline bool IsDelim(unsigned char c) { return c == '(' || c == ')' || c == '<' || c == '>' || c == '[' || c == ']' || c == '{' || c == '}' || c == '/' || c == '%'; }
inline bool IsDigit(unsigned char c) { return c >= '0' && c <= '9'; }
inline int HexVal(unsigned char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

void SkipWs(const std::string& s, size_t& p) {
  while (p < s.size()) {
    unsigned char c = s[p];
    if (IsWs(c)) p++;
    else if (c == '%') { while (p < s.size() && s[p] != '\n' && s[p] != '\r') p++; }
    else break;
  }
}

bool ReadInt(const std::string& s, size_t& p, long long& v) {
  size_t q = p;
  bool neg = false;
  if (q < s.size() && (s[q] == '+' || s[q] == '-')) { neg = s[q] == '-'; q++; }
  if (q >= s.size() || !IsDigit(s[q])) return false;
  v = 0;
  int digits = 0;
  while (q < s.size() && IsDigit(s[q])) { if (digits++ < 18) v = v * 10 + (s[q] - '0'); q++; }
  if (q < s.size() && s[q] == '.') return false;  // a real, not an integer
  if (neg) v = -v;
  p = q;
  return true;
}

bool At(const std::string& s, size_t p, const char* k) {
  size_t n = strlen(k);
  return p + n <= s.size() && memcmp(s.data() + p, k, n) == 0;
}

P ParseObj(const std::string& s, size_t& p, int depth) {
  SkipWs(s, p);
  if (p >= s.size() || depth > 200) return nullptr;
  unsigned char c = s.at(p);
  if (c == '/') {
    p++;
    std::string n;
    while (p < s.size() && !IsWs(s[p]) && !IsDelim(s[p])) {
      if (s[p] == '#' && p + 2 < s.size() && HexVal(s[p + 1]) >= 0 && HexVal(s[p + 2]) >= 0) {
        n += (char)(HexVal(s[p + 1]) * 16 + HexVal(s[p + 2]));
        p += 3;
      } else n += s[p++];
    }
    return MakeName(n);
  }
  if (c == '(') {
    p++;
    int lvl = 1;
    std::string out;
    while (p < s.size()) {
      char ch = s[p++];
      if (ch == '\\') {
        if (p >= s.size()) break;
        char e = s[p++];
        switch (e) {
          case 'n': out += '\n'; break;
          case 'r': out += '\r'; break;
          case 't': out += '\t'; break;
          case 'b': out += '\b'; break;
          case 'f': out += '\f'; break;
          case '\r': if (p < s.size() && s[p] == '\n') p++; break;
          case '\n': break;
          default:
            if (e >= '0' && e <= '7') {
              int v = e - '0';
              for (int k = 0; k < 2 && p < s.size() && s[p] >= '0' && s[p] <= '7'; k++) v = v * 8 + (s[p++] - '0');
              out += (char)(v & 0xFF);
            } else out += e;
        }
      } else if (ch == '(') { lvl++; out += ch; }
      else if (ch == ')') { if (--lvl == 0) break; out += ch; }
      else out += ch;
    }
    return MakeStr(out);
  }
  if (c == '<') {
    if (p + 1 < s.size() && s[p + 1] == '<') {
      p += 2;
      P d = MakeDict();
      for (;;) {
        SkipWs(s, p);
        if (p >= s.size()) break;
        if (s[p] == '>') { p += (p + 1 < s.size() && s[p + 1] == '>') ? 2 : 1; break; }
        size_t before = p;
        P k = ParseObj(s, p, depth + 1);
        if (!k) { if (p == before) p++; continue; }
        if (k->t != T::Name) continue;
        SkipWs(s, p);
        if (p < s.size() && s[p] == '>') { d->Set(k->s, MakeNull()); continue; }
        before = p;
        P v = ParseObj(s, p, depth + 1);
        if (!v) { if (p == before) p++; v = MakeNull(); }
        d->Set(k->s, v);
      }
      return d;
    }
    p++;
    std::string out;
    int hi = -1;
    while (p < s.size() && s[p] != '>') {
      int h = HexVal(s[p++]);
      if (h < 0) continue;
      if (hi < 0) hi = h;
      else { out += (char)(hi * 16 + h); hi = -1; }
    }
    if (hi >= 0) out += (char)(hi * 16);
    if (p < s.size()) p++;
    return MakeStr(out, true);
  }
  if (c == '[') {
    p++;
    P a = MakeArr();
    for (;;) {
      SkipWs(s, p);
      if (p >= s.size()) break;
      if (s[p] == ']') { p++; break; }
      size_t before = p;
      P v = ParseObj(s, p, depth + 1);
      if (!v) { if (p == before) p++; continue; }
      a->a.push_back(v);
    }
    return a;
  }
  if (c == ']' || c == '>' || c == ')' || c == '{' || c == '}') return nullptr;
  if (IsDigit(c) || c == '+' || c == '-' || c == '.') {
    size_t st = p;
    while (p < s.size() && (IsDigit(s[p]) || s[p] == '+' || s[p] == '-' || s[p] == '.')) p++;
    std::string t = s.substr(st, p - st);
    bool isInt = t.find('.') == std::string::npos;
    if (isInt) {
      long long n = atoll(t.c_str());
      size_t q = p;
      SkipWs(s, q);
      long long g;
      if (n >= 0 && ReadInt(s, q, g) && g >= 0 && g < 65536) {
        SkipWs(s, q);
        if (q < s.size() && s[q] == 'R' && (q + 1 >= s.size() || IsWs(s[q + 1]) || IsDelim(s[q + 1]))) { p = q + 1; return MakeRef((int)n, (int)g); }
      }
      return MakeInt(n);
    }
    return MakeReal(atof(t.c_str()));
  }
  size_t st = p;
  while (p < s.size() && !IsWs(s[p]) && !IsDelim(s[p])) p++;
  if (p == st) { p++; return MakeNull(); }
  std::string kw = s.substr(st, p - st);
  if (kw == "true") return MakeBool(true);
  if (kw == "false") return MakeBool(false);
  return MakeNull();
}

// ------------------------------------------------------------------ serializer

void EscName(std::string& o, const std::string& n) {
  o += '/';
  for (unsigned char c : n) {
    if (c < 0x21 || c > 0x7E || c == '#' || IsDelim(c)) { char b[4]; snprintf(b, 4, "#%02X", c); o += b; }
    else o += (char)c;
  }
}

void EscStr(std::string& o, const Obj& x) {
  bool hex = x.hex;
  if (!hex) for (unsigned char c : x.s) if ((c < 32 && c != '\n' && c != '\r' && c != '\t') || c > 126) { hex = true; break; }
  if (hex) {
    static const char* H = "0123456789ABCDEF";
    o += '<';
    for (unsigned char c : x.s) { o += H[c >> 4]; o += H[c & 15]; }
    o += '>';
    return;
  }
  o += '(';
  for (char c : x.s) {
    if (c == '(' || c == ')' || c == '\\') { o += '\\'; o += c; }
    else if (c == '\r') o += "\\r";
    else if (c == '\n') o += "\\n";
    else if (c == '\t') o += "\\t";
    else o += c;
  }
  o += ')';
}

void Write(std::string& o, const P& x, const std::function<void(std::string&, int)>& ref, int depth = 0) {
  if (!x || depth > 300) { o += "null"; return; }
  switch (x->t) {
    case T::Null: o += "null"; break;
    case T::Bool: o += x->b ? "true" : "false"; break;
    case T::Num: o += x->isInt ? std::to_string((long long)x->n) : Num(x->n, 6); break;
    case T::Str: EscStr(o, *x); break;
    case T::Name: EscName(o, x->s); break;
    case T::Array:
      o += '[';
      for (size_t i = 0; i < x->a.size(); i++) { if (i) o += ' '; Write(o, x->a[i], ref, depth + 1); }
      o += ']';
      break;
    case T::Dict: case T::Stream:
      o += "<<";
      for (auto& kv : x->d) {
        if (x->t == T::Stream && kv.first == "Length") continue;
        EscName(o, kv.first);
        o += ' ';
        Write(o, kv.second, ref, depth + 1);
      }
      if (x->t == T::Stream) o += "/Length " + std::to_string(x->data.size());
      o += ">>";
      break;
    case T::Ref: ref(o, x->num); break;
  }
}

}  // namespace

std::string Serialize(const P& o) {
  std::string s;
  Write(s, o, [](std::string& out, int n) { out += std::to_string(n) + " 0 R"; });
  return s;
}

P ParseObject(const std::string& s, size_t& p) { return ParseObj(s, p, 0); }

void ParseContent(const std::string& s, const std::function<void(const std::string& op, std::vector<P>& args)>& op) {
  ParseContentEx(s, [&](const std::string& o, std::vector<P>& a, size_t, size_t) { op(o, a); });
}

void ParseContentEx(const std::string& s, const std::function<void(const std::string& op, std::vector<P>& args, size_t start, size_t end)>& op) {
  std::vector<P> args;
  size_t p = 0, start = 0;
  while (p < s.size()) {
    SkipWs(s, p);
    if (p >= s.size()) break;
    if (args.empty()) start = p;
    unsigned char c = s.at(p);
    if (c == '/' || c == '(' || c == '<' || c == '[' || IsDigit(c) || c == '+' || c == '-' || c == '.') {
      size_t before = p;
      P o = ParseObj(s, p, 0);
      if (p == before) p++;
      if (o) { if (args.size() < 4096) args.push_back(o); }
      continue;
    }
    if (IsDelim(c)) { p++; continue; }  // stray ) ] > { }
    size_t st = p;
    while (p < s.size() && !IsWs(s[p]) && !IsDelim(s[p])) p++;
    std::string kw = s.substr(st, p - st);
    if (kw == "true") { args.push_back(MakeBool(true)); continue; }
    if (kw == "false") { args.push_back(MakeBool(false)); continue; }
    if (kw == "null") { args.push_back(MakeNull()); continue; }
    if (kw == "BI") {
      args.clear();
      for (;;) {
        SkipWs(s, p);
        if (p >= s.size()) break;
        if (At(s, p, "ID") && (p + 2 >= s.size() || IsWs(s[p + 2]))) { p += 2; break; }
        size_t before = p;
        P o = ParseObj(s, p, 0);
        if (p == before) p++;
        if (o) args.push_back(o);
      }
      if (p < s.size()) p++;  // single white-space after ID
      size_t e = p;
      for (;;) {
        e = s.find("EI", e);
        if (e == std::string::npos) { e = s.size(); break; }
        if ((e == 0 || IsWs(s[e - 1])) && (e + 2 >= s.size() || IsWs(s[e + 2]) || IsDelim(s[e + 2]))) break;
        e += 2;
      }
      p = std::min(s.size(), e + 2);
      op("BI", args, start, p);
      args.clear();
      continue;
    }
    op(kw, args, start, p);
    args.clear();
  }
}

static const uint16_t kPdfDocHigh[] = {  // 0x80..0xA0
  0x2022, 0x2020, 0x2021, 0x2026, 0x2014, 0x2013, 0x0192, 0x2044, 0x2039, 0x203A, 0x2212, 0x2030, 0x201E, 0x201C, 0x201D, 0x2018,
  0x2019, 0x201A, 0x2122, 0xFB01, 0xFB02, 0x0141, 0x0152, 0x0160, 0x0178, 0x017D, 0x0131, 0x0142, 0x0153, 0x0161, 0x017E, 0xFFFD, 0x20AC};
static const uint16_t kPdfDocLow[] = {0x02D8, 0x02C7, 0x02C6, 0x02D9, 0x02DD, 0x02DB, 0x02DA, 0x02DC};  // 0x18..0x1F

std::wstring DecodeTextString(const std::string& s) {
  std::wstring o;
  if (s.size() >= 2 && (uint8_t)s[0] == 0xFE && (uint8_t)s[1] == 0xFF) {
    for (size_t i = 2; i + 1 < s.size(); i += 2) o += (wchar_t)(((uint8_t)s[i] << 8) | (uint8_t)s[i + 1]);
    return o;
  }
  if (s.size() >= 2 && (uint8_t)s[0] == 0xFF && (uint8_t)s[1] == 0xFE) {
    for (size_t i = 2; i + 1 < s.size(); i += 2) o += (wchar_t)(((uint8_t)s[i + 1] << 8) | (uint8_t)s[i]);
    return o;
  }
  if (s.size() >= 3 && (uint8_t)s[0] == 0xEF && (uint8_t)s[1] == 0xBB && (uint8_t)s[2] == 0xBF) {
    for (size_t i = 3; i < s.size();) {
      uint8_t c = (uint8_t)s[i];
      uint32_t cp;
      int n;
      if (c < 0x80) { cp = c; n = 1; }
      else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; n = 2; }
      else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; n = 3; }
      else { cp = c & 0x07; n = 4; }
      for (int k = 1; k < n && i + k < s.size(); k++) cp = (cp << 6) | ((uint8_t)s[i + k] & 0x3F);
      i += n;
      if (cp >= 0x10000) { cp -= 0x10000; o += (wchar_t)(0xD800 + (cp >> 10)); o += (wchar_t)(0xDC00 + (cp & 0x3FF)); }
      else o += (wchar_t)cp;
    }
    return o;
  }
  for (unsigned char c : s) {
    if (c >= 0x18 && c <= 0x1F) o += (wchar_t)kPdfDocLow[c - 0x18];
    else if (c >= 0x80 && c <= 0xA0) o += (wchar_t)kPdfDocHigh[c - 0x80];
    else o += (wchar_t)c;
  }
  return o;
}

P MakeTextString(const std::wstring& s) {
  bool ascii = true;
  for (wchar_t c : s) if (c > 126 || (c < 32 && c != L'\n' && c != L'\r' && c != L'\t')) { ascii = false; break; }
  if (ascii) { std::string a; for (wchar_t c : s) a += (char)c; return MakeStr(a); }
  return MakeStr(Utf16BeText(s), true);
}

// ------------------------------------------------------------------ document

P Document::Resolve(const P& o, int depth) {
  P x = o;
  while (x && x->t == T::Ref && depth++ < 32) x = GetObj(x->num);
  return x;
}

Document::Document() = default;
Document::~Document() = default;

int Document::AddObj(P o) {
  int n = next_++;
  cache_[n] = o ? o : MakeNull();
  edited_.insert(n);
  orig_[n] = MakeNull();
  return n;
}

void Document::SetObj(int num, P o) {
  if (num <= 0) return;
  if (!orig_.count(num)) orig_[num] = GetObj(num);
  cache_[num] = o ? o : MakeNull();
  edited_.insert(num);
  next_ = std::max(next_, num + 1);
}

std::map<int, P> Document::Overrides() const {
  std::map<int, P> m;
  for (int n : edited_) { auto it = cache_.find(n); if (it != cache_.end()) m[n] = it->second; }
  return m;
}

void Document::RestoreOverrides(const std::map<int, P>& state) {
  for (int n : edited_) {
    auto it = state.find(n);
    if (it != state.end()) cache_[n] = it->second;
    else { auto o = orig_.find(n); cache_[n] = o != orig_.end() && o->second ? o->second : MakeNull(); }
  }
}

std::string Document::FileId0() const {
  P id = trailer ? trailer->Get("ID") : nullptr;
  if (id && id->t == T::Array && !id->a.empty() && id->a[0] && id->a[0]->t == T::Str) return id->a[0]->s;
  return std::string();
}

P Document::DecryptObj(const P& o, int num, int gen, int depth) {
  if (!o || depth > 100) return o;
  switch (o->t) {
    case T::Str: { P c = Clone(o); c->s = sec_->Decrypt(o->s, num, gen, false); return c; }
    case T::Array: for (auto& x : o->a) x = DecryptObj(x, num, gen, depth + 1); return o;
    case T::Dict: for (auto& kv : o->d) kv.second = DecryptObj(kv.second, num, gen, depth + 1); return o;
    case T::Stream: {
      P ty = o->Get("Type");
      bool xref = ty && ty->t == T::Name && ty->s == "XRef";
      bool meta = ty && ty->t == T::Name && ty->s == "Metadata" && !sec_->encryptMetadata;
      for (auto& kv : o->d) kv.second = DecryptObj(kv.second, num, gen, depth + 1);
      if (!xref && !meta) o->data = sec_->Decrypt(o->data, num, gen, true);
      return o;
    }
    default: return o;
  }
}

bool Document::SetupSecurity(const std::string& password, std::string* err) {
  P enc = trailer ? trailer->Get("Encrypt") : nullptr;
  if (!enc || enc->t == T::Null) return true;
  encrypted = true;
  if (enc->t == T::Ref) encNum_ = enc->num;
  P e = Resolve(enc);
  auto fail = [&](const char* why) { locked = true; if (err) *err = why; return false; };
  if (!e || !e->IsDict()) return fail("the encryption dictionary is missing");
  P f = Resolve(e->Get("Filter"));
  if (!f || f->t != T::Name || f->s != "Standard") return fail("unsupported security handler");
  auto num = [&](const P& d, const char* k, double def) { P v = d ? Resolve(d->Get(k)) : nullptr; return v && v->t == T::Num ? v->n : def; };
  auto str = [&](const char* k) { P v = Resolve(e->Get(k)); return v && v->t == T::Str ? v->s : std::string(); };
  auto s = std::make_unique<Security>();
  s->V = (int)num(e, "V", 0);
  s->R = (int)num(e, "R", 2);
  s->P = (int32_t)(int64_t)num(e, "P", -4);
  s->O = str("O"); s->U = str("U"); s->OE = str("OE"); s->UE = str("UE"); s->Perms = str("Perms");
  P em = Resolve(e->Get("EncryptMetadata"));
  s->encryptMetadata = !(em && em->t == T::Bool && !em->b);
  int bits = (int)num(e, "Length", 40);
  s->lengthBytes = std::max(5, std::min(16, bits / 8));
  s->id0 = FileId0();
  if (s->V >= 4) {
    P cf = Resolve(e->Get("CF"));
    auto cipher = [&](const char* key) {
      P nm = Resolve(e->Get(key));
      if (!nm || nm->t != T::Name || nm->s == "Identity") return Cipher::None;
      P c = cf && cf->IsDict() ? Resolve(cf->Get(nm->s)) : nullptr;
      P m = c && c->IsDict() ? Resolve(c->Get("CFM")) : nullptr;
      std::string cfm = m && m->t == T::Name ? m->s : "None";
      if (cfm == "V2") { int l = (int)num(c, "Length", 16); s->lengthBytes = l > 40 ? l / 8 : l; if (s->lengthBytes < 5 || s->lengthBytes > 16) s->lengthBytes = 16; return Cipher::RC4; }
      if (cfm == "AESV2") { s->lengthBytes = 16; return Cipher::AESV2; }
      if (cfm == "AESV3") { s->lengthBytes = 32; return Cipher::AESV3; }
      return Cipher::None;
    };
    s->stmF = cipher("StmF");
    s->strF = cipher("StrF");
  } else {
    s->stmF = s->strF = Cipher::RC4;
  }
  if (!s->Supported()) return fail("unsupported encryption revision");
  if (!s->Authenticate(password) && !(password.size() && s->Authenticate(""))) {
    sec_ = std::move(s);
    sec_->key.clear();
    needPassword = true;
    return fail(password.empty() ? "a password is required" : "the password is incorrect");
  }
  sec_ = std::move(s);
  // objects read so far (the encryption dictionary) are re-read through the decryption path
  for (auto it = cache_.begin(); it != cache_.end();) { if (it->first != encNum_) it = cache_.erase(it); else ++it; }
  objstm_.clear();
  return true;
}

P Document::ParseIndirect(size_t off, int expectNum) {
  size_t p = off;
  SkipWs(buf_, p);
  long long n, g;
  if (!ReadInt(buf_, p, n)) return nullptr;
  SkipWs(buf_, p);
  if (!ReadInt(buf_, p, g)) return nullptr;
  SkipWs(buf_, p);
  if (!At(buf_, p, "obj")) return nullptr;
  p += 3;
  if (expectNum >= 0 && n != expectNum) return nullptr;
  P o = ParseObj(buf_, p, 0);
  if (!o) o = MakeNull();
  size_t q = p;
  SkipWs(buf_, q);
  if (o->t == T::Dict && At(buf_, q, "stream")) {
    q += 6;
    if (q < buf_.size() && buf_[q] == '\r') q++;
    if (q < buf_.size() && buf_[q] == '\n') q++;
    long long len = -1;
    P L = o->Get("Length");
    if (L && L->t == T::Ref) {
      if (!loading_.count(L->num)) { P r = GetObj(L->num); if (r && r->t == T::Num) len = (long long)r->n; }
    } else if (L && L->t == T::Num) len = (long long)L->n;
    size_t start = q, end = std::string::npos;
    if (len >= 0 && start + (size_t)len <= buf_.size()) {
      size_t k = start + (size_t)len;
      while (k < buf_.size() && IsWs(buf_[k])) k++;
      if (At(buf_, k, "endstream")) end = start + (size_t)len;
    }
    if (end == std::string::npos) {
      size_t f = buf_.find("endstream", start);
      if (f == std::string::npos) f = buf_.size();
      end = f;
      if (end > start && buf_[end - 1] == '\n') end--;
      if (end > start && buf_[end - 1] == '\r') end--;
    }
    o->t = T::Stream;
    o->data = buf_.substr(start, end - start);
  }
  return o;
}

P Document::LoadFromObjStm(int stm, uint32_t index, int num) {
  auto it = objstm_.find(stm);
  if (it == objstm_.end()) {
    P s = GetObj(stm);
    auto& slot = objstm_[stm];
    if (!s || s->t != T::Stream) return nullptr;
    auto dec = std::make_shared<std::string>();
    if (!Decode(s, *dec)) return nullptr;
    P N = Resolve(s->Get("N")), F = Resolve(s->Get("First"));
    if (!N || !F || N->t != T::Num || F->t != T::Num) return nullptr;
    size_t p = 0, first = (size_t)F->n;
    for (int i = 0; i < (int)N->n; i++) {
      long long on, oo;
      SkipWs(*dec, p);
      if (!ReadInt(*dec, p, on)) break;
      SkipWs(*dec, p);
      if (!ReadInt(*dec, p, oo)) break;
      slot.first.push_back({(int)on, first + (size_t)oo});
    }
    slot.second = dec;
    it = objstm_.find(stm);
  }
  auto& ent = it->second.first;
  if (!it->second.second) return nullptr;
  size_t off = std::string::npos;
  if (index < ent.size() && ent[index].first == num) off = ent[index].second;
  else for (auto& e : ent) if (e.first == num) { off = e.second; break; }
  if (off == std::string::npos || off >= it->second.second->size()) return nullptr;
  return ParseObj(*it->second.second, off, 0);
}

P Document::GetObj(int num) {
  auto c = cache_.find(num);
  if (c != cache_.end()) return c->second;
  if (loading_.count(num)) return nullptr;
  loading_.insert(num);
  P o;
  auto x = xref_.find(num);
  if (x != xref_.end()) {
    if (x->second.type == 1) {
      o = ParseIndirect((size_t)x->second.a, num);
      if (!o && !scanned_) {
        Scan();
        repaired = true;
        x = xref_.find(num);
        if (x != xref_.end() && x->second.type == 1) o = ParseIndirect((size_t)x->second.a, num);
      }
    } else if (x->second.type == 2) o = LoadFromObjStm((int)x->second.a, x->second.b, num);
    if (o && x != xref_.end() && x->second.type == 1 && sec_ && !sec_->key.empty() && num != encNum_) o = DecryptObj(o, num, (int)x->second.b);
  }
  loading_.erase(num);
  if (!o) o = MakeNull();
  cache_[num] = o;
  return o;
}

bool Document::ReadXrefStream(const P& s) {
  std::string dec;
  if (!Decode(s, dec)) return false;
  P W = Resolve(s->Get("W"));
  if (!W || W->t != T::Array || W->a.size() < 3) return false;
  int w[3];
  for (int i = 0; i < 3; i++) { P v = Resolve(W->a[i]); w[i] = v && v->t == T::Num ? (int)v->n : 0; if (w[i] < 0 || w[i] > 8) return false; }
  std::vector<long long> idx;
  P I = Resolve(s->Get("Index"));
  if (I && I->t == T::Array) for (auto& v : I->a) { P r = Resolve(v); idx.push_back(r && r->t == T::Num ? (long long)r->n : 0); }
  else { P S = Resolve(s->Get("Size")); idx = {0, S && S->t == T::Num ? (long long)S->n : 0}; }
  size_t row = (size_t)w[0] + w[1] + w[2], pos = 0;
  if (!row) return false;
  for (size_t k = 0; k + 1 < idx.size(); k += 2) {
    for (long long j = 0; j < idx[k + 1]; j++) {
      if (pos + row > dec.size()) return true;
      uint64_t f[3] = {0, 0, 0};
      for (int i = 0; i < 3; i++) for (int b = 0; b < w[i]; b++) f[i] = (f[i] << 8) | (uint8_t)dec[pos++];
      int type = w[0] ? (int)f[0] : 1;
      int num = (int)(idx[k] + j);
      if (!xref_.count(num) && type <= 2) xref_[num] = {(char)type, f[1], (uint32_t)f[2]};
    }
  }
  return true;
}

bool Document::ReadXref(size_t off, std::set<size_t>& seen, int depth) {
  if (depth > 64 || seen.count(off) || off >= buf_.size()) return false;
  seen.insert(off);
  size_t p = off;
  SkipWs(buf_, p);
  if (At(buf_, p, "xref")) {
    p += 4;
    for (;;) {
      SkipWs(buf_, p);
      size_t q = p;
      long long st, cnt;
      if (!ReadInt(buf_, q, st)) break;
      SkipWs(buf_, q);
      if (!ReadInt(buf_, q, cnt)) break;
      p = q;
      for (long long k = 0; k < cnt; k++) {
        long long o, g;
        SkipWs(buf_, p);
        if (!ReadInt(buf_, p, o)) break;
        SkipWs(buf_, p);
        if (!ReadInt(buf_, p, g)) break;
        SkipWs(buf_, p);
        char ty = p < buf_.size() ? buf_[p] : 'f';
        p++;
        int num = (int)(st + k);
        if (!xref_.count(num)) xref_[num] = {(char)(ty == 'n' ? 1 : 0), (uint64_t)o, (uint32_t)g};
      }
    }
    SkipWs(buf_, p);
    if (!At(buf_, p, "trailer")) return !xref_.empty();
    p += 7;
    P t = ParseObj(buf_, p, 0);
    if (!t || t->t != T::Dict) return false;
    if (!trailer) trailer = t;
    P xs = t->Get("XRefStm");
    if (xs && xs->t == T::Num) { P s = ParseIndirect((size_t)xs->n, -1); if (s && s->t == T::Stream) ReadXrefStream(s); }
    P prev = t->Get("Prev");
    if (prev && prev->t == T::Num) ReadXref((size_t)prev->n, seen, depth + 1);
    return true;
  }
  P s = ParseIndirect(off, -1);
  if (!s || s->t != T::Stream) return false;
  P ty = s->Get("Type");
  if (!ty || ty->s != "XRef") return false;
  if (!trailer) { trailer = Clone(s); trailer->t = T::Dict; trailer->data.clear(); }
  ReadXrefStream(s);
  P prev = s->Get("Prev");
  if (prev && prev->t == T::Num) ReadXref((size_t)prev->n, seen, depth + 1);
  return true;
}

void Document::Scan() {
  scanned_ = true;
  std::map<int, P> keep;  // objects created or replaced by the editor survive the rescan
  for (auto& kv : cache_) if (edited_.count(kv.first) || !xref_.count(kv.first)) keep[kv.first] = kv.second;
  std::map<int, XEntry> found;
  size_t pos = 0;
  while ((pos = buf_.find("obj", pos)) != std::string::npos) {
    size_t e = pos;
    pos += 3;
    if (pos < buf_.size() && !IsWs(buf_[pos]) && !IsDelim(buf_[pos])) continue;
    size_t j = e;
    while (j > 0 && IsWs(buf_[j - 1])) j--;
    if (j == e) continue;
    size_t ge = j;
    while (j > 0 && IsDigit(buf_[j - 1])) j--;
    if (j == ge || ge - j > 5) continue;
    size_t gs = j;
    while (j > 0 && IsWs(buf_[j - 1])) j--;
    if (j == gs) continue;
    size_t ne = j;
    while (j > 0 && IsDigit(buf_[j - 1])) j--;
    if (j == ne || ne - j > 9) continue;
    if (j > 0 && !IsWs(buf_[j - 1]) && !IsDelim(buf_[j - 1])) continue;
    int num = atoi(buf_.substr(j, ne - j).c_str()), gen = atoi(buf_.substr(gs, ge - gs).c_str());
    found[num] = {1, (uint64_t)j, (uint32_t)gen};
  }
  for (auto& f : found) xref_[f.first] = f.second;
  cache_.clear();
  objstm_.clear();
  // Recover object-stream entries from any cross-reference streams and find a trailer.
  P best;
  for (auto& f : found) {
    P o = GetObj(f.first);
    if (o && o->t == T::Stream) {
      P ty = o->Get("Type");
      if (ty && ty->t == T::Name && ty->s == "XRef") {
        ReadXrefStream(o);
        if (o->Get("Root")) { best = Clone(o); best->t = T::Dict; best->data.clear(); }
      }
    }
  }
  cache_.clear();
  objstm_.clear();
  size_t tp = buf_.size();
  while (tp > 0) {
    tp = buf_.rfind("trailer", tp - 1);
    if (tp == std::string::npos) break;
    size_t p = tp + 7;
    P t = ParseObj(buf_, p, 0);
    if (t && t->t == T::Dict && t->Get("Root")) { best = t; break; }
    if (tp == 0) break;
  }
  if (best) trailer = best;
  for (auto& kv : xref_) next_ = std::max(next_, kv.first + 1);
  for (auto& kv : keep) { if (kv.first != encNum_ || !cache_.count(kv.first)) cache_[kv.first] = kv.second; next_ = std::max(next_, kv.first + 1); }
}

void Document::CollectPages(const P& node, int num, P res, P mbox, P cbox, P rot, std::set<const Obj*>& seen, int depth) {
  if (!node || !node->IsDict() || depth > 64 || seen.count(node.get())) return;
  seen.insert(node.get());
  if (P r = node->Get("Resources")) res = r;
  if (P r = node->Get("MediaBox")) mbox = r;
  if (P r = node->Get("CropBox")) cbox = r;
  if (P r = node->Get("Rotate")) rot = r;
  P kids = Resolve(node->Get("Kids"));
  P type = Resolve(node->Get("Type"));
  bool isPage = type && type->t == T::Name && type->s == "Page";
  if (!isPage && kids && kids->t == T::Array) {
    for (auto& k : kids->a) CollectPages(Resolve(k), k && k->t == T::Ref ? k->num : 0, res, mbox, cbox, rot, seen, depth + 1);
    return;
  }
  if (!isPage && !(type && type->s == "Pages") && !node->Get("Contents") && !mbox) return;
  if (!isPage && type && type->s == "Pages") return;  // empty page-tree node
  Page pg;
  pg.dict = Clone(node);
  pg.dict->t = T::Dict;
  pg.dict->data.clear();
  pg.dict->Erase("Kids");
  pg.dict->Set("Resources", res ? res : MakeDict());
  if (!mbox) mbox = MakeArr({MakeInt(0), MakeInt(0), MakeInt(612), MakeInt(792)});
  pg.dict->Set("MediaBox", mbox);
  if (cbox) pg.dict->Set("CropBox", cbox);
  if (rot) pg.dict->Set("Rotate", rot);
  pg.orig = num;
  if (num) origPages_.insert(num);
  pages.push_back(pg);
}

bool Document::BuildPages() {
  pages.clear();
  origPages_.clear();
  if (!root || !root->IsDict()) return false;
  P pr = root->Get("Pages");
  std::set<const Obj*> seen;
  CollectPages(Resolve(pr), pr && pr->t == T::Ref ? pr->num : 0, nullptr, nullptr, nullptr, nullptr, seen, 0);
  return !pages.empty();
}

bool Document::Load(const std::string& file, std::string* err, const std::string& password) {
  buf_ = file;
  size_t hdr = buf_.find("%PDF-");
  if (hdr == std::string::npos || hdr > 1024) { if (err) *err = "not a PDF file"; return false; }
  bool ok = false;
  size_t sx = buf_.rfind("startxref");
  if (sx != std::string::npos) {
    size_t p = sx + 9;
    SkipWs(buf_, p);
    long long off;
    if (ReadInt(buf_, p, off) && off >= 0 && (size_t)off < buf_.size()) {
      std::set<size_t> seen;
      ok = ReadXref((size_t)off, seen, 0);
      // some writers count offsets from the %PDF header rather than the file start
      if (!ok && hdr > 0) { seen.clear(); ok = ReadXref((size_t)off + hdr, seen, 0); }
    }
  }
  auto findRoot = [&]() {
    root = trailer ? Resolve(trailer->Get("Root")) : nullptr;
    if (!root || !root->IsDict()) {
      root = nullptr;
      for (auto& kv : xref_) {
        if (kv.second.type == 0) continue;
        P o = GetObj(kv.first);
        P ty = o ? o->Get("Type") : nullptr;
        if (o && o->t == T::Dict && ty && ty->t == T::Name && ty->s == "Catalog") { root = o; break; }
      }
    }
  };
  if (!ok) { Scan(); repaired = true; }
  if (!SetupSecurity(password, err)) return false;
  findRoot();
  if (!root && !scanned_) { Scan(); repaired = true; findRoot(); }
  if (!root) { if (err) *err = "the document catalog was not found"; return false; }
  for (auto& kv : xref_) next_ = std::max(next_, kv.first + 1);
  if (trailer) { P sz = trailer->Get("Size"); if (sz && sz->t == T::Num) next_ = std::max(next_, (int)sz->n); }
  if (!BuildPages() && !scanned_) {
    Scan();
    repaired = true;
    findRoot();
    BuildPages();
  }
  if (pages.empty()) { if (err) *err = "the document has no pages"; return false; }
  return true;
}

// ------------------------------------------------------------------ filters

static bool InflateZ(const std::string& in, std::string& out) {
  std::vector<uint8_t> o;
  const uint8_t* p = (const uint8_t*)in.data();
  size_t n = in.size();
  bool hdr = n >= 2 && (p[0] & 0x0F) == 8 && ((p[0] << 8) | p[1]) % 31 == 0;
  bool ok = hdr ? Inflate(p + 2, n - 2, o) : Inflate(p, n, o);
  if (!ok && o.empty()) ok = hdr ? Inflate(p, n, o) : (n > 2 && Inflate(p + 2, n - 2, o));
  if (!ok && o.empty()) return false;
  out.assign((const char*)o.data(), o.size());
  return true;
}

static bool Unpredict(std::string& d, int pred, int colors, int bpc, int cols) {
  if (pred <= 1) return true;
  int bpp = std::max(1, colors * bpc / 8);
  size_t rowLen = ((size_t)cols * colors * bpc + 7) / 8;
  if (!rowLen) return false;
  if (pred == 2) {
    if (bpc != 8) return true;
    for (size_t r = 0; r + rowLen <= d.size(); r += rowLen)
      for (size_t i = bpp; i < rowLen; i++) d[r + i] = (char)((uint8_t)d[r + i] + (uint8_t)d[r + i - bpp]);
    return true;
  }
  std::string out;
  std::vector<uint8_t> prev(rowLen, 0), cur(rowLen);
  size_t p = 0;
  while (p < d.size()) {
    int ft = (uint8_t)d[p++];
    size_t n = std::min(rowLen, d.size() - p);
    for (size_t i = 0; i < rowLen; i++) cur[i] = i < n ? (uint8_t)d[p + i] : 0;
    p += n;
    for (size_t i = 0; i < rowLen; i++) {
      uint8_t a = i >= (size_t)bpp ? cur[i - bpp] : 0, b = prev[i], c = i >= (size_t)bpp ? prev[i - bpp] : 0;
      switch (ft) {
        case 1: cur[i] = (uint8_t)(cur[i] + a); break;
        case 2: cur[i] = (uint8_t)(cur[i] + b); break;
        case 3: cur[i] = (uint8_t)(cur[i] + ((a + b) >> 1)); break;
        case 4: {
          int pp = a + b - c, pa = abs(pp - a), pb = abs(pp - b), pc = abs(pp - c);
          cur[i] = (uint8_t)(cur[i] + (pa <= pb && pa <= pc ? a : pb <= pc ? b : c));
          break;
        }
        default: break;
      }
    }
    out.append((const char*)cur.data(), rowLen);
    prev = cur;
  }
  d.swap(out);
  return true;
}

bool Document::Decode(const P& stream, std::string& out) {
  if (!stream || stream->t != T::Stream) return false;
  std::vector<std::string> filters;
  std::vector<P> parms;
  P f = Resolve(stream->Get("Filter"));
  if (!f) f = Resolve(stream->Get("F"));
  P dp = Resolve(stream->Get("DecodeParms"));
  if (!dp) dp = Resolve(stream->Get("DP"));
  if (f && f->t == T::Name) { filters.push_back(f->s); parms.push_back(dp); }
  else if (f && f->t == T::Array) {
    for (size_t i = 0; i < f->a.size(); i++) {
      P n = Resolve(f->a[i]);
      filters.push_back(n && n->t == T::Name ? n->s : "");
      parms.push_back(dp && dp->t == T::Array && i < dp->a.size() ? Resolve(dp->a[i]) : nullptr);
    }
  }
  std::string cur = stream->data;
  for (size_t i = 0; i < filters.size(); i++) {
    const std::string& name = filters[i];
    std::string next;
    if (name == "FlateDecode" || name == "Fl") {
      if (!InflateZ(cur, next)) return false;
      P pm = parms[i];
      if (pm && pm->IsDict()) {
        auto iv = [&](const char* k, int def) { P v = Resolve(pm->Get(k)); return v && v->t == T::Num ? (int)v->n : def; };
        Unpredict(next, iv("Predictor", 1), iv("Colors", 1), iv("BitsPerComponent", 8), iv("Columns", 1));
      }
    } else if (name == "ASCIIHexDecode" || name == "AHx") {
      int hi = -1;
      for (char c : cur) {
        if (c == '>') break;
        int h = HexVal((unsigned char)c);
        if (h < 0) continue;
        if (hi < 0) hi = h; else { next += (char)(hi * 16 + h); hi = -1; }
      }
      if (hi >= 0) next += (char)(hi * 16);
    } else if (name == "ASCII85Decode" || name == "A85") {
      uint32_t v = 0;
      int n = 0;
      size_t st = cur.find("<~") == 0 ? 2 : 0;
      for (size_t k = st; k < cur.size(); k++) {
        char c = cur[k];
        if (c == '~') break;
        if (c == 'z' && n == 0) { next.append(4, '\0'); continue; }
        if (c < '!' || c > 'u') continue;
        v = v * 85 + (c - '!');
        if (++n == 5) { for (int b = 3; b >= 0; b--) next += (char)((v >> (b * 8)) & 0xFF); v = 0; n = 0; }
      }
      if (n > 1) {
        for (int k = n; k < 5; k++) v = v * 85 + 84;
        for (int b = 3; b >= 5 - n; b--) next += (char)((v >> (b * 8)) & 0xFF);
      }
    } else return false;
    cur.swap(next);
  }
  out.swap(cur);
  return true;
}

// ------------------------------------------------------------------ geometry

static bool ReadRect(Document& d, const P& o, Box& b) {
  P a = d.Resolve(o);
  if (!a || a->t != T::Array || a->a.size() < 4) return false;
  double v[4];
  for (int i = 0; i < 4; i++) { P x = d.Resolve(a->a[i]); if (!x || x->t != T::Num) return false; v[i] = x->n; }
  b.x0 = std::min(v[0], v[2]); b.x1 = std::max(v[0], v[2]);
  b.y0 = std::min(v[1], v[3]); b.y1 = std::max(v[1], v[3]);
  return b.W() > 0 && b.H() > 0;
}

Box Document::PageBox(const Page& p) {
  Box m, c;
  if (!ReadRect(*this, p.dict->Get("MediaBox"), m)) m = Box();
  if (ReadRect(*this, p.dict->Get("CropBox"), c)) {
    Box r{std::max(m.x0, c.x0), std::max(m.y0, c.y0), std::min(m.x1, c.x1), std::min(m.y1, c.y1)};
    if (r.W() > 0 && r.H() > 0) return r;
  }
  return m;
}

int Document::Rotation(const Page& p) {
  P r = Resolve(p.dict->Get("Rotate"));
  int v = r && r->t == T::Num ? (int)r->n : 0;
  v = ((v % 360) + 360) % 360;
  return (v + 45) / 90 * 90 % 360;
}

void Document::DisplaySize(const Page& p, double& w, double& h) {
  Box b = PageBox(p);
  int r = Rotation(p);
  w = (r == 90 || r == 270) ? b.H() : b.W();
  h = (r == 90 || r == 270) ? b.W() : b.H();
}

std::string Document::DisplayMatrix(const Page& pg) {
  Box b = PageBox(pg);
  double a, bb, c, d, e, f;
  switch (Rotation(pg)) {
    case 90: a = 0; bb = 1; c = 1; d = 0; e = b.x0; f = b.y0; break;
    case 180: a = -1; bb = 0; c = 0; d = 1; e = b.x1; f = b.y0; break;
    case 270: a = 0; bb = -1; c = -1; d = 0; e = b.x1; f = b.y1; break;
    default: a = 1; bb = 0; c = 0; d = -1; e = b.x0; f = b.y1; break;
  }
  return Num(a) + " " + Num(bb) + " " + Num(c) + " " + Num(d) + " " + Num(e) + " " + Num(f) + " cm\n";
}

// ------------------------------------------------------------------ editing

void Document::Rotate(Page& pg, int delta) {
  int r = ((Rotation(pg) + delta) % 360 + 360) % 360;
  pg.dict = Clone(pg.dict);
  pg.dict->Set("Rotate", MakeInt(r));
}

Page Document::MakeBlank(double w, double h) {
  Page pg;
  pg.dict = MakeDict();
  pg.dict->Set("Type", MakeName("Page"));
  pg.dict->Set("MediaBox", MakeArr({MakeInt(0), MakeInt(0), MakeReal(w), MakeReal(h)}));
  pg.dict->Set("Resources", MakeDict());
  return pg;
}

std::vector<Page> Document::Absorb(Document& other) {
  std::map<int, int> map;
  std::vector<int> queue;
  auto mapRef = [&](int n) -> int {
    auto it = map.find(n);
    if (it != map.end()) return it->second;
    int nn = next_++;
    map[n] = nn;
    queue.push_back(n);
    return nn;
  };
  std::function<P(const P&, int)> copy = [&](const P& o, int depth) -> P {
    if (!o || depth > 300) return o;
    switch (o->t) {
      case T::Ref: return MakeRef(mapRef(o->num));
      case T::Array: { P c = Clone(o); for (auto& x : c->a) x = copy(x, depth + 1); return c; }
      case T::Dict: case T::Stream: { P c = Clone(o); for (auto& kv : c->d) kv.second = copy(kv.second, depth + 1); return c; }
      default: return o;
    }
  };
  std::vector<Page> out;
  for (auto& pg : other.pages) if (pg.orig && !map.count(pg.orig)) { int nn = next_++; map[pg.orig] = nn; origPages_.insert(nn); }
  for (auto& pg : other.pages) {
    Page np;
    P d = Clone(pg.dict);
    d->Erase("Parent");
    np.dict = copy(d, 0);
    np.orig = pg.orig ? map[pg.orig] : 0;
    out.push_back(np);
  }
  while (!queue.empty()) {
    int n = queue.back();
    queue.pop_back();
    P o = other.GetObj(n);
    cache_[map[n]] = o ? copy(o, 0) : MakeNull();
  }
  return out;
}

std::string Document::NewResName(const Page& pg, const std::string& category, const std::string& prefix) {
  P r = Resolve(pg.dict->Get("Resources"));
  P sub = r && r->IsDict() ? Resolve(r->Get(category)) : nullptr;
  for (;;) {
    std::string n = prefix + std::to_string(++resSeq_);
    if (!sub || !sub->IsDict() || !sub->Get(n)) return n;
  }
}

void Document::AppendContent(Page& pg, const std::string& content, const std::vector<std::pair<std::string, std::pair<std::string, P>>>& res) {
  P d = Clone(pg.dict);
  P r = Resolve(d->Get("Resources"));
  P nr = r && r->IsDict() ? Clone(r) : MakeDict();
  nr->t = T::Dict;
  nr->data.clear();
  for (auto& e : res) {
    P sub = Resolve(nr->Get(e.first));
    P ns = sub && sub->t == T::Dict ? Clone(sub) : MakeDict();
    ns->Set(e.second.first, e.second.second);
    nr->Set(e.first, ns);
  }
  d->Set("Resources", nr);
  std::vector<P> items;
  P c = d->Get("Contents");
  if (c) {
    P rc = Resolve(c);
    if (rc && rc->t == T::Array) { for (auto& x : rc->a) if (x && x->t == T::Ref) items.push_back(x); }
    else if (c->t == T::Ref && rc && rc->t == T::Stream) items.push_back(c);
    else if (c->t == T::Stream) items.push_back(Ref(c));
  }
  if (!items.empty()) {
    items.insert(items.begin(), Ref(MakeStream("q\n")));
    items.push_back(Ref(MakeFlateStream("Q\n" + content)));
  } else items.push_back(Ref(MakeFlateStream(content)));
  d->Set("Contents", MakeArr(items));
  pg.dict = d;
}

// ------------------------------------------------------------------ writer

static P EncryptDict(const Security& s) {
  P e = MakeDict();
  e->Set("Filter", MakeName("Standard"));
  e->Set("V", MakeInt(s.V));
  e->Set("R", MakeInt(s.R));
  e->Set("Length", MakeInt(s.lengthBytes * 8));
  e->Set("P", MakeInt(s.P));
  e->Set("O", MakeStr(s.O, true));
  e->Set("U", MakeStr(s.U, true));
  if (s.V >= 4) {
    Cipher c = s.stmF != Cipher::None ? s.stmF : s.strF;
    const char* cfm = c == Cipher::AESV3 ? "AESV3" : c == Cipher::AESV2 ? "AESV2" : "V2";
    P sf = MakeDict();
    sf->Set("Type", MakeName("CryptFilter"));
    sf->Set("AuthEvent", MakeName("DocOpen"));
    sf->Set("CFM", MakeName(cfm));
    sf->Set("Length", MakeInt(s.lengthBytes));
    P cf = MakeDict();
    cf->Set("StdCF", sf);
    e->Set("CF", cf);
    e->Set("StmF", MakeName(s.stmF == Cipher::None ? "Identity" : "StdCF"));
    e->Set("StrF", MakeName(s.strF == Cipher::None ? "Identity" : "StdCF"));
    if (!s.encryptMetadata) e->Set("EncryptMetadata", MakeBool(false));
  }
  if (s.R >= 5) {
    e->Set("OE", MakeStr(s.OE, true));
    e->Set("UE", MakeStr(s.UE, true));
    e->Set("Perms", MakeStr(s.Perms, true));
  }
  return e;
}

// Deep copy of a direct object with all strings (and the stream data) encrypted.
static P EncryptCopy(const Security& sec, const P& o, int num, int depth = 0) {
  if (!o || depth > 300) return o;
  switch (o->t) {
    case T::Str: { P c = Clone(o); c->s = sec.Encrypt(o->s, num, 0, false); c->hex = true; return c; }
    case T::Array: { P c = Clone(o); for (auto& x : c->a) x = EncryptCopy(sec, x, num, depth + 1); return c; }
    case T::Dict: case T::Stream: {
      P c = Clone(o);
      for (auto& kv : c->d) kv.second = EncryptCopy(sec, kv.second, num, depth + 1);
      if (o->t == T::Stream) {
        P ty = o->Get("Type");
        bool meta = ty && ty->t == T::Name && ty->s == "Metadata" && !sec.encryptMetadata;
        if (!meta) c->data = sec.Encrypt(o->data, num, 0, true);
      }
      return c;
    }
    default: return o;
  }
}

bool Document::Save(std::string& out, const std::vector<Page>& list, const SaveOptions& opt) {
  if (locked || !root) return false;
  std::map<int, P> over;
  std::set<int> used;
  int pagesNum = next_++;
  std::vector<P> kids;
  for (auto& pg : list) {
    int n;
    if (pg.orig && !used.count(pg.orig)) { n = pg.orig; used.insert(n); }
    else n = next_++;
    P d = Clone(pg.dict);
    d->t = T::Dict;
    d->data.clear();
    d->Set("Type", MakeName("Page"));
    d->Set("Parent", MakeRef(pagesNum));
    over[n] = d;
    kids.push_back(MakeRef(n));
  }
  for (int n : origPages_) if (!used.count(n)) over[n] = nullptr;
  P pagesDict = MakeDict();
  pagesDict->Set("Type", MakeName("Pages"));
  pagesDict->Set("Kids", MakeArr(kids));
  pagesDict->Set("Count", MakeInt((long long)kids.size()));
  over[pagesNum] = pagesDict;
  P cat = Clone(root);
  cat->t = T::Dict;
  cat->data.clear();
  cat->Set("Type", MakeName("Catalog"));
  cat->Set("Pages", MakeRef(pagesNum));
  int rootNum = next_++;
  over[rootNum] = cat;
  P info = trailer ? Resolve(trailer->Get("Info")) : nullptr;
  P ni = info && info->t == T::Dict ? Clone(info) : MakeDict();
  ni->Set("Producer", MakeStr(opt.producer));
  if (opt.setInfo) {
    for (auto& kv : opt.info) {
      if (kv.second.empty()) ni->Erase(kv.first);
      else ni->Set(kv.first, MakeTextString(kv.second));
    }
    cat->Erase("Metadata");  // the XMP copy would contradict the new values
  }
  {
    time_t now = time(nullptr);
    struct tm g;
#ifdef _WIN32
    gmtime_s(&g, &now);
#else
    gmtime_r(&now, &g);
#endif
    char b[32];
    snprintf(b, sizeof(b), "D:%04d%02d%02d%02d%02d%02dZ", g.tm_year + 1900, g.tm_mon + 1, g.tm_mday, g.tm_hour, g.tm_min, g.tm_sec);
    ni->Set("ModDate", MakeStr(b));
  }
  int infoNum = next_++;
  over[infoNum] = ni;

  std::map<int, int> outNum;
  std::vector<int> order;
  auto exists = [&](int n) {
    auto o = over.find(n);
    if (o != over.end()) return o->second != nullptr;
    if (cache_.count(n)) return cache_[n] && cache_[n]->t != T::Null ? true : xref_.count(n) > 0;
    auto x = xref_.find(n);
    return x != xref_.end() && x->second.type != 0;
  };
  auto alloc = [&](int n) {
    auto it = outNum.find(n);
    if (it != outNum.end()) return it->second;
    int k = (int)order.size() + 1;
    outNum[n] = k;
    order.push_back(n);
    return k;
  };
  std::function<void(std::string&, int)> ref = [&](std::string& o, int n) {
    if (!exists(n)) { o += "null"; return; }
    o += std::to_string(alloc(n)) + " 0 R";
  };
  alloc(rootNum);
  alloc(infoNum);
  const Security* sec = opt.security && !opt.security->key.empty() ? opt.security : nullptr;
  // phase 1: serialise every reachable object (numbers are assigned as references are met)
  struct Body { std::string dict, data; bool stream = false; };
  std::vector<Body> bodies;
  for (size_t i = 0; i < order.size(); i++) {
    int n = order[i];
    auto ov = over.find(n);
    P o = ov != over.end() ? ov->second : GetObj(n);
    Body b;
    if (o && o->t == T::Stream) {
      b.stream = true;
      if (opt.compress && !o->Get("Filter") && !o->Get("DecodeParms") && o->data.size() > 32) {
        P z = MakeFlateStream(o->data);
        P c = Clone(o);
        c->data = z->data;
        c->Set("Filter", MakeName("FlateDecode"));
        o = c;
      }
    }
    if (sec && (b.stream || !opt.compress)) o = EncryptCopy(*sec, o, (int)i + 1);
    Write(b.dict, o, ref);
    if (b.stream) b.data = o->data;
    bodies.push_back(std::move(b));
  }
  std::string id;
  {
    std::random_device rd;
    std::mt19937_64 rng(((uint64_t)rd() << 32) ^ (uint64_t)time(nullptr) ^ buf_.size());
    for (int i = 0; i < 16; i++) id += (char)(rng() & 0xFF);
  }
  std::string id0 = sec && !sec->id0.empty() ? sec->id0 : id;
  P tr = MakeDict();
  tr->Set("Root", MakeRef(rootNum));
  tr->Set("Info", MakeRef(infoNum));
  tr->Set("ID", MakeArr({MakeStr(id0, true), MakeStr(id, true)}));
  if (sec) tr->Set("Encrypt", EncryptDict(*sec));

  out.clear();
  out.reserve(buf_.size() + 4096);
  out += "%PDF-1.7\n%\xE2\xE3\xCF\xD3\n";
  const size_t total = bodies.size();
  if (!opt.compress) {
    std::vector<size_t> offsets;
    for (size_t i = 0; i < total; i++) {
      offsets.push_back(out.size());
      out += std::to_string(i + 1) + " 0 obj\n" + bodies[i].dict;
      if (bodies[i].stream) { out += "\nstream\n"; out += bodies[i].data; out += "\nendstream"; }
      out += "\nendobj\n";
    }
    size_t xref = out.size();
    out += "xref\n0 " + std::to_string(total + 1) + "\n0000000000 65535 f \n";
    for (size_t off : offsets) { char b[32]; snprintf(b, sizeof(b), "%010zu 00000 n \n", off); out += b; }
    tr->Set("Size", MakeInt((long long)total + 1));
    out += "trailer\n";
    Write(out, tr, ref);
    out += "\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
    return true;
  }
  // phase 2 (compressed): streams as indirect objects, everything else in object streams,
  // then a cross-reference stream.
  struct XE { int type; uint64_t f2; uint32_t f3; };
  std::vector<XE> xe(total + 1, {0, 0, 0});
  xe[0] = {0, 0, 65535};
  std::vector<std::pair<std::vector<int>, int>> stms;  // members, object number
  int nextNum = (int)total + 1;
  for (size_t i = 0; i < total; i++) {
    if (bodies[i].stream) {
      xe[i + 1] = {1, out.size(), 0};
      out += std::to_string(i + 1) + " 0 obj\n" + bodies[i].dict + "\nstream\n" + bodies[i].data + "\nendstream\nendobj\n";
    } else {
      if (stms.empty() || stms.back().first.size() >= 100) stms.push_back({{}, nextNum++});
      xe[i + 1] = {2, (uint64_t)stms.back().second, (uint32_t)stms.back().first.size()};
      stms.back().first.push_back((int)i + 1);
    }
  }
  xe.resize(nextNum + 1, {0, 0, 0});
  for (auto& st : stms) {
    std::string hdr, body;
    for (int m : st.first) {
      hdr += std::to_string(m) + " " + std::to_string(body.size()) + " ";
      body += bodies[m - 1].dict + "\n";
    }
    P s = MakeFlateStream(hdr + body);
    s->Set("Type", MakeName("ObjStm"));
    s->Set("N", MakeInt((long long)st.first.size()));
    s->Set("First", MakeInt((long long)hdr.size()));
    if (sec) s = EncryptCopy(*sec, s, st.second);
    xe[st.second] = {1, out.size(), 0};
    std::string d;
    Write(d, s, ref);
    out += std::to_string(st.second) + " 0 obj\n" + d + "\nstream\n" + s->data + "\nendstream\nendobj\n";
  }
  int xrefNum = nextNum;
  size_t xrefOff = out.size();
  xe[xrefNum] = {1, xrefOff, 0};
  std::string rows;
  for (auto& e : xe) {
    rows += (char)e.type;
    for (int k = 3; k >= 0; k--) rows += (char)((e.f2 >> (k * 8)) & 0xFF);
    rows += (char)((e.f3 >> 8) & 0xFF);
    rows += (char)(e.f3 & 0xFF);
  }
  P xs = MakeFlateStream(rows);
  for (auto& kv : tr->d) xs->Set(kv.first, kv.second);
  xs->Set("Type", MakeName("XRef"));
  xs->Set("Size", MakeInt((long long)xe.size()));
  xs->Set("W", MakeArr({MakeInt(1), MakeInt(4), MakeInt(2)}));
  std::string d;
  Write(d, xs, ref);
  out += std::to_string(xrefNum) + " 0 obj\n" + d + "\nstream\n" + xs->data + "\nendstream\nendobj\n";
  out += "startxref\n" + std::to_string(xrefOff) + "\n%%EOF\n";
  return true;
}

// ------------------------------------------------------------------ document level

std::wstring Document::InfoText(const std::string& key) {
  P info = trailer ? Resolve(trailer->Get("Info")) : nullptr;
  P v = info && info->IsDict() ? Resolve(info->Get(key)) : nullptr;
  return v && v->t == T::Str ? DecodeTextString(v->s) : std::wstring();
}

P Document::NameTreeLookup(const P& node0, const std::string& key, int depth) {
  P node = Resolve(node0);
  if (!node || !node->IsDict() || depth > 32) return nullptr;
  P names = Resolve(node->Get("Names"));
  if (names && names->t == T::Array) {
    for (size_t i = 0; i + 1 < names->a.size(); i += 2) {
      P k = Resolve(names->a[i]);
      if (k && k->t == T::Str && k->s == key) return names->a[i + 1];
    }
  }
  P kids = Resolve(node->Get("Kids"));
  if (kids && kids->t == T::Array) {
    for (auto& k : kids->a) {
      P kid = Resolve(k);
      if (!kid || !kid->IsDict()) continue;
      P lim = Resolve(kid->Get("Limits"));
      if (lim && lim->t == T::Array && lim->a.size() >= 2) {
        P lo = Resolve(lim->a[0]), hi = Resolve(lim->a[1]);
        if (lo && hi && lo->t == T::Str && hi->t == T::Str && (key < lo->s || key > hi->s)) continue;
      }
      if (P r = NameTreeLookup(kid, key, depth + 1)) return r;
    }
  }
  return nullptr;
}

int Document::DestPage(const P& dest0, double* top, int depth) {
  P d = Resolve(dest0);
  if (!d || depth > 8) return 0;
  if (d->t == T::Name || d->t == T::Str) {
    P target;
    if (d->t == T::Name) {
      P dests = root ? Resolve(root->Get("Dests")) : nullptr;
      if (dests && dests->IsDict()) target = dests->Get(d->s);
    }
    if (!target && root) {
      P names = Resolve(root->Get("Names"));
      if (names && names->IsDict()) target = NameTreeLookup(names->Get("Dests"), d->s);
    }
    return target ? DestPage(target, top, depth + 1) : 0;
  }
  if (d->IsDict()) return DestPage(d->Get("D"), top, depth + 1);
  if (d->t != T::Array || d->a.empty()) return 0;
  P pg = d->a[0];
  if (top && d->a.size() >= 2) {
    P mode = Resolve(d->a[1]);
    std::string m = mode && mode->t == T::Name ? mode->s : "";
    size_t idx = m == "XYZ" ? 3 : (m == "FitH" || m == "FitBH") ? 2 : m == "FitR" ? 5 : 0;
    P v = idx && idx < d->a.size() ? Resolve(d->a[idx]) : nullptr;
    *top = v && v->t == T::Num ? v->n : -1;
  }
  return pg && pg->t == T::Ref ? pg->num : 0;
}

std::vector<OutlineItem> Document::Outline() {
  std::vector<OutlineItem> out;
  P ol = root ? Resolve(root->Get("Outlines")) : nullptr;
  if (!ol || !ol->IsDict()) return out;
  std::set<const Obj*> seen;
  std::function<void(const P&, int)> walk = [&](const P& first, int level) {
    if (level > 32) return;
    for (P it = Resolve(first); it && it->IsDict() && !seen.count(it.get()) && out.size() < 20000; it = Resolve(it->Get("Next"))) {
      seen.insert(it.get());
      OutlineItem item;
      P t = Resolve(it->Get("Title"));
      item.title = t && t->t == T::Str ? DecodeTextString(t->s) : std::wstring();
      for (auto& c : item.title) if (c < 32) c = L' ';
      item.level = level;
      P dest = it->Get("Dest");
      if (!dest) {
        P a = Resolve(it->Get("A"));
        P s = a && a->IsDict() ? Resolve(a->Get("S")) : nullptr;
        if (s && s->t == T::Name && s->s == "GoTo") dest = a->Get("D");
      }
      item.pageNum = dest ? DestPage(dest, &item.top) : 0;
      P cnt = Resolve(it->Get("Count"));
      item.open = cnt && cnt->t == T::Num && cnt->n > 0;
      out.push_back(item);
      walk(it->Get("First"), level + 1);
    }
  };
  walk(ol->Get("First"), 0);
  return out;
}

}  // namespace qcsd::pdf
