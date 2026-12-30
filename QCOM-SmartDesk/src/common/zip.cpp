// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
#include "zip.h"
#include <cstring>
#include <algorithm>

namespace qcsd {

// ---------------- CRC32 ----------------
uint32_t Crc32(const uint8_t* p, size_t n, uint32_t crc) {
  static uint32_t table[256];
  static bool init = false;
  if (!init) {
    for (uint32_t i = 0; i < 256; i++) {
      uint32_t c = i;
      for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
      table[i] = c;
    }
    init = true;
  }
  crc = ~crc;
  for (size_t i = 0; i < n; i++) crc = table[(crc ^ p[i]) & 0xFF] ^ (crc >> 8);
  return ~crc;
}

// ---------------- Inflate (RFC 1951), puff-style canonical decoder ----------------
namespace {
struct InState {
  const uint8_t* in; size_t inlen, pos; uint32_t bitbuf; int bitcnt;
  std::vector<uint8_t>* out; bool err;
};
int Bits(InState& s, int need) {
  uint32_t val = s.bitbuf;
  while (s.bitcnt < need) {
    if (s.pos >= s.inlen) { s.err = true; return 0; }
    val |= (uint32_t)s.in[s.pos++] << s.bitcnt;
    s.bitcnt += 8;
  }
  s.bitbuf = val >> need;
  s.bitcnt -= need;
  return (int)(val & ((1u << need) - 1));
}
struct Huff { short count[16]; short symbol[320]; };
int Decode(InState& s, const Huff& h) {
  int code = 0, first = 0, index = 0;
  for (int len = 1; len < 16; len++) {
    code |= Bits(s, 1);
    if (s.err) return -1;
    int count = h.count[len];
    if (code - count < first) return h.symbol[index + (code - first)];
    index += count;
    first += count;
    first <<= 1;
    code <<= 1;
  }
  s.err = true;
  return -1;
}
int Construct(Huff& h, const short* length, int n) {
  for (int len = 0; len < 16; len++) h.count[len] = 0;
  for (int sym = 0; sym < n; sym++) h.count[length[sym]]++;
  if (h.count[0] == n) return 0;
  int left = 1;
  for (int len = 1; len < 16; len++) { left <<= 1; left -= h.count[len]; if (left < 0) return left; }
  short offs[16];
  offs[1] = 0;
  for (int len = 1; len < 15; len++) offs[len + 1] = offs[len] + h.count[len];
  for (int sym = 0; sym < n; sym++) if (length[sym] != 0) h.symbol[offs[length[sym]]++] = (short)sym;
  return left;
}
const short kLBase[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
const short kLExt[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
const short kDBase[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
const short kDExt[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

bool Codes(InState& s, const Huff& lc, const Huff& dc) {
  auto& out = *s.out;
  for (;;) {
    int sym = Decode(s, lc);
    if (sym < 0 || s.err) return false;
    if (sym < 256) out.push_back((uint8_t)sym);
    else if (sym == 256) return true;
    else {
      sym -= 257;
      if (sym >= 29) return false;
      int len = kLBase[sym] + Bits(s, kLExt[sym]);
      int ds = Decode(s, dc);
      if (ds < 0 || ds >= 30) return false;
      size_t dist = kDBase[ds] + Bits(s, kDExt[ds]);
      if (s.err || dist > out.size()) return false;
      size_t from = out.size() - dist;
      for (int i = 0; i < len; i++) out.push_back(out[from + i]);
    }
  }
}
}  // namespace

bool Inflate(const uint8_t* src, size_t n, std::vector<uint8_t>& out, size_t expected) {
  InState s = {src, n, 0, 0, 0, &out, false};
  out.clear();
  if (expected) out.reserve(expected);
  static Huff fl, fd;
  static bool fixedInit = false;
  if (!fixedInit) {
    short len[288];
    int i = 0;
    for (; i < 144; i++) len[i] = 8;
    for (; i < 256; i++) len[i] = 9;
    for (; i < 280; i++) len[i] = 7;
    for (; i < 288; i++) len[i] = 8;
    Construct(fl, len, 288);
    for (i = 0; i < 30; i++) len[i] = 5;
    Construct(fd, len, 30);
    fixedInit = true;
  }
  int last;
  do {
    last = Bits(s, 1);
    int type = Bits(s, 2);
    if (s.err) return false;
    if (type == 0) {
      s.bitbuf = 0; s.bitcnt = 0;
      if (s.pos + 4 > n) return false;
      unsigned len = src[s.pos] | (src[s.pos + 1] << 8);
      s.pos += 4;
      if (s.pos + len > n) return false;
      out.insert(out.end(), src + s.pos, src + s.pos + len);
      s.pos += len;
    } else if (type == 1) {
      if (!Codes(s, fl, fd)) return false;
    } else if (type == 2) {
      static const short order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
      short lengths[320];
      int nlen = Bits(s, 5) + 257, ndist = Bits(s, 5) + 1, ncode = Bits(s, 4) + 4;
      if (s.err || nlen > 286 || ndist > 30) return false;
      int idx;
      for (idx = 0; idx < ncode; idx++) lengths[order[idx]] = (short)Bits(s, 3);
      for (; idx < 19; idx++) lengths[order[idx]] = 0;
      Huff lc, dc;
      if (Construct(lc, lengths, 19) != 0) return false;
      idx = 0;
      while (idx < nlen + ndist) {
        int sym = Decode(s, lc);
        if (sym < 0) return false;
        if (sym < 16) lengths[idx++] = (short)sym;
        else {
          short len = 0;
          int rep;
          if (sym == 16) { if (idx == 0) return false; len = lengths[idx - 1]; rep = 3 + Bits(s, 2); }
          else if (sym == 17) rep = 3 + Bits(s, 3);
          else rep = 11 + Bits(s, 7);
          if (idx + rep > nlen + ndist) return false;
          while (rep--) lengths[idx++] = len;
        }
      }
      int e = Construct(lc, lengths, nlen);
      if (e < 0 || (e > 0 && nlen - lc.count[0] != 1)) return false;
      e = Construct(dc, lengths + nlen, ndist);
      if (e < 0 || (e > 0 && ndist - dc.count[0] != 1)) return false;
      if (!Codes(s, lc, dc)) return false;
    } else return false;
  } while (!last);
  return true;
}

// ---------------- Deflate: LZ77 (hash chains) + fixed Huffman ----------------
namespace {
struct BitOut {
  std::vector<uint8_t> v; uint32_t buf = 0; int cnt = 0;
  void Put(uint32_t bits, int n) {
    buf |= bits << cnt;
    cnt += n;
    while (cnt >= 8) { v.push_back((uint8_t)buf); buf >>= 8; cnt -= 8; }
  }
  void Flush() { if (cnt > 0) v.push_back((uint8_t)buf); buf = 0; cnt = 0; }
};
uint32_t Rev(uint32_t c, int n) { uint32_t r = 0; for (int i = 0; i < n; i++) { r = (r << 1) | (c & 1); c >>= 1; } return r; }
void PutLit(BitOut& b, int sym) {
  if (sym < 144) b.Put(Rev(0x30 + sym, 8), 8);
  else if (sym < 256) b.Put(Rev(0x190 + sym - 144, 9), 9);
  else if (sym < 280) b.Put(Rev(sym - 256, 7), 7);
  else b.Put(Rev(0xC0 + sym - 280, 8), 8);
}
void PutMatch(BitOut& b, int len, int dist) {
  int li = 28;
  while (li > 0 && kLBase[li] > len) li--;
  PutLit(b, 257 + li);
  if (kLExt[li]) b.Put(len - kLBase[li], kLExt[li]);
  int di = 29;
  while (di > 0 && kDBase[di] > dist) di--;
  b.Put(Rev(di, 5), 5);
  if (kDExt[di]) b.Put(dist - kDBase[di], kDExt[di]);
}
}  // namespace

std::vector<uint8_t> Deflate(const uint8_t* src, size_t n) {
  BitOut b;
  b.Put(1, 1);  // final block
  b.Put(1, 2);  // fixed Huffman
  const int HBITS = 15, HSIZE = 1 << HBITS, WIN = 32768, MAXCHAIN = 48;
  std::vector<int> head(HSIZE, -1), prev(n ? n : 1, -1);
  auto hash = [&](size_t i) { return ((src[i] << 10) ^ (src[i + 1] << 5) ^ src[i + 2]) & (HSIZE - 1); };
  size_t i = 0;
  while (i < n) {
    int bestLen = 0, bestDist = 0;
    if (i + 2 < n) {
      int h = hash(i);
      int cand = head[h];
      int chain = 0;
      size_t maxLen = std::min<size_t>(258, n - i);
      while (cand >= 0 && (int)(i - cand) <= WIN && chain++ < MAXCHAIN) {
        if (src[cand + bestLen] == src[i + bestLen]) {
          size_t l = 0;
          while (l < maxLen && src[cand + l] == src[i + l]) l++;
          if ((int)l > bestLen) { bestLen = (int)l; bestDist = (int)(i - cand); if (l == maxLen) break; }
        }
        cand = prev[cand];
      }
      prev[i] = head[h];
      head[h] = (int)i;
    }
    if (bestLen >= 3) {
      PutMatch(b, bestLen, bestDist);
      for (int k = 1; k < bestLen; k++) {
        size_t j = i + k;
        if (j + 2 < n) { int h = hash(j); prev[j] = head[h]; head[h] = (int)j; }
      }
      i += bestLen;
    } else {
      PutLit(b, src[i]);
      i++;
    }
  }
  PutLit(b, 256);
  b.Flush();
  return b.v;
}

// ---------------- ZipReader ----------------
static uint16_t R16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t R32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }

bool ZipReader::Open(const std::vector<uint8_t>& d) {
  data_ = &d;
  entries_.clear();
  names_.clear();
  if (d.size() < 22) return false;
  size_t eocd = std::string::npos;
  size_t lo = d.size() > 65557 ? d.size() - 65557 : 0;
  for (size_t i = d.size() - 22 + 1; i-- > lo;) {
    if (R32(&d[i]) == 0x06054b50) { eocd = i; break; }
  }
  if (eocd == std::string::npos) return false;
  uint16_t count = R16(&d[eocd + 10]);
  uint32_t cdoff = R32(&d[eocd + 16]);
  size_t p = cdoff;
  for (int k = 0; k < count; k++) {
    if (p + 46 > d.size() || R32(&d[p]) != 0x02014b50) return false;
    Entry e;
    e.method = R16(&d[p + 10]);
    e.csize = R32(&d[p + 20]);
    e.usize = R32(&d[p + 24]);
    uint16_t nl = R16(&d[p + 28]), xl = R16(&d[p + 30]), cl = R16(&d[p + 32]);
    e.offset = R32(&d[p + 42]);
    if (p + 46 + nl > d.size()) return false;
    std::string name((const char*)&d[p + 46], nl);
    std::replace(name.begin(), name.end(), '\\', '/');
    std::string key = name;
    for (auto& c : key) c = (char)tolower((unsigned char)c);
    entries_[key] = e;
    names_.push_back(name);
    p += 46 + nl + xl + cl;
  }
  return true;
}
bool ZipReader::Has(const std::string& name) const {
  std::string k = name;
  if (!k.empty() && k[0] == '/') k = k.substr(1);
  for (auto& c : k) c = (char)tolower((unsigned char)c);
  return entries_.count(k) > 0;
}
bool ZipReader::Read(const std::string& name, std::vector<uint8_t>& out) const {
  std::string k = name;
  if (!k.empty() && k[0] == '/') k = k.substr(1);
  for (auto& c : k) c = (char)tolower((unsigned char)c);
  auto it = entries_.find(k);
  if (it == entries_.end()) return false;
  const auto& d = *data_;
  const Entry& e = it->second;
  if ((size_t)e.offset + 30 > d.size() || R32(&d[e.offset]) != 0x04034b50) return false;
  size_t start = e.offset + 30 + R16(&d[e.offset + 26]) + R16(&d[e.offset + 28]);
  if (start + e.csize > d.size()) return false;
  if (e.method == 0) { out.assign(d.begin() + start, d.begin() + start + e.csize); return true; }
  if (e.method == 8) return Inflate(&d[start], e.csize, out, e.usize);
  return false;
}
std::string ZipReader::ReadText(const std::string& name) const {
  std::vector<uint8_t> b;
  if (!Read(name, b)) return {};
  return std::string(b.begin(), b.end());
}
std::vector<std::string> ZipReader::Names() const { return names_; }

// ---------------- ZipWriter ----------------
static void W16(std::vector<uint8_t>& v, uint16_t x) { v.push_back(x & 255); v.push_back(x >> 8); }
static void W32(std::vector<uint8_t>& v, uint32_t x) { for (int i = 0; i < 4; i++) v.push_back((x >> (8 * i)) & 255); }

void ZipWriter::Add(const std::string& name, const uint8_t* p, size_t n) {
  Entry e;
  e.name = name;
  e.crc = Crc32(p, n);
  e.usize = (uint32_t)n;
  std::vector<uint8_t> comp;
  e.method = 0;
  if (n > 64) {
    comp = Deflate(p, n);
    if (comp.size() < n) e.method = 8;
  }
  e.csize = e.method == 8 ? (uint32_t)comp.size() : (uint32_t)n;
  e.offset = (uint32_t)buf_.size();
  W32(buf_, 0x04034b50); W16(buf_, 20); W16(buf_, 0x0800); W16(buf_, e.method);
  W16(buf_, 0); W16(buf_, 0x5821);  // time, date (2024-01-01)
  W32(buf_, e.crc); W32(buf_, e.csize); W32(buf_, e.usize);
  W16(buf_, (uint16_t)name.size()); W16(buf_, 0);
  buf_.insert(buf_.end(), name.begin(), name.end());
  if (e.method == 8) buf_.insert(buf_.end(), comp.begin(), comp.end());
  else buf_.insert(buf_.end(), p, p + n);
  entries_.push_back(e);
}
std::vector<uint8_t> ZipWriter::Finish() {
  uint32_t cdStart = (uint32_t)buf_.size();
  for (auto& e : entries_) {
    W32(buf_, 0x02014b50); W16(buf_, 20); W16(buf_, 20); W16(buf_, 0x0800); W16(buf_, e.method);
    W16(buf_, 0); W16(buf_, 0x5821);
    W32(buf_, e.crc); W32(buf_, e.csize); W32(buf_, e.usize);
    W16(buf_, (uint16_t)e.name.size()); W16(buf_, 0); W16(buf_, 0); W16(buf_, 0); W16(buf_, 0);
    W32(buf_, 0); W32(buf_, e.offset);
    buf_.insert(buf_.end(), e.name.begin(), e.name.end());
  }
  uint32_t cdSize = (uint32_t)buf_.size() - cdStart;
  W32(buf_, 0x06054b50); W16(buf_, 0); W16(buf_, 0);
  W16(buf_, (uint16_t)entries_.size()); W16(buf_, (uint16_t)entries_.size());
  W32(buf_, cdSize); W32(buf_, cdStart); W16(buf_, 0);
  return std::move(buf_);
}

std::string ResolvePart(const std::string& baseDir, const std::string& target) {
  if (!target.empty() && target[0] == '/') return target.substr(1);
  std::vector<std::string> parts;
  std::string all = baseDir.empty() ? target : baseDir + "/" + target;
  size_t s = 0;
  while (s <= all.size()) {
    size_t e = all.find('/', s);
    if (e == std::string::npos) e = all.size();
    std::string seg = all.substr(s, e - s);
    if (seg == "..") { if (!parts.empty()) parts.pop_back(); }
    else if (!seg.empty() && seg != ".") parts.push_back(seg);
    s = e + 1;
  }
  std::string r;
  for (size_t i = 0; i < parts.size(); i++) { if (i) r += "/"; r += parts[i]; }
  return r;
}

}  // namespace qcsd
