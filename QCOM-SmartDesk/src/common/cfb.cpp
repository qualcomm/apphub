// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
#include "cfb.h"
#include <algorithm>
#include <cstring>
#include <cwctype>
#include <functional>

namespace qcsd {

namespace {

const uint32_t kEnd = 0xFFFFFFFE, kFree = 0xFFFFFFFF, kFatSec = 0xFFFFFFFD, kNoStream = 0xFFFFFFFF;
const uint8_t kSig[8] = {0xD0, 0xCF, 0x11, 0xE0, 0xA1, 0xB1, 0x1A, 0xE1};

uint16_t U16At(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
uint32_t U32At(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
void Put16(std::vector<uint8_t>& b, size_t at, uint16_t v) { b[at] = (uint8_t)v; b[at + 1] = (uint8_t)(v >> 8); }
void Put32(std::vector<uint8_t>& b, size_t at, uint32_t v) { for (int i = 0; i < 4; i++) b[at + i] = (uint8_t)(v >> (8 * i)); }

std::wstring Upper(const std::wstring& s) {
  std::wstring r = s;
  for (auto& c : r) c = (wchar_t)towupper(c);
  return r;
}

// MS-CFB directory ordering: shorter names first, then upper-case code unit comparison.
bool CfbLess(const std::wstring& a, const std::wstring& b) {
  if (a.size() != b.size()) return a.size() < b.size();
  return Upper(a) < Upper(b);
}

}  // namespace

bool IsCfb(const std::vector<uint8_t>& d) { return d.size() >= 512 && memcmp(d.data(), kSig, 8) == 0; }

bool CfbReader::ReadSector(uint32_t s, std::vector<uint8_t>& out) const {
  uint64_t off = (uint64_t)(s + 1) * secSize_;
  if (off >= data_->size()) return false;
  size_t n = (size_t)std::min<uint64_t>(secSize_, data_->size() - off);
  out.insert(out.end(), data_->begin() + (size_t)off, data_->begin() + (size_t)off + n);
  if (n < secSize_) out.resize(out.size() + (secSize_ - n), 0);  // truncated last sector
  return true;
}

bool CfbReader::Chain(uint32_t start, std::vector<uint32_t>& out, bool mini) const {
  const std::vector<uint32_t>& fat = mini ? minifat_ : fat_;
  uint32_t s = start;
  size_t guard = 0;
  while (s != kEnd && s != kFree) {
    if (s >= fat.size() || ++guard > fat.size()) return false;
    out.push_back(s);
    s = fat[s];
  }
  return true;
}

void CfbReader::Walk(int node, const std::wstring& prefix, int depth) {
  // In-order walk of the sibling tree; children of storages get "name/" prefixes.
  std::vector<int> stack;
  std::vector<bool> seen(entries_.size(), false);
  std::function<void(int, int)> visit = [&](int n, int d) {
    if (n < 0 || n >= (int)entries_.size() || seen[n] || d > 64) return;
    seen[n] = true;
    Entry& e = entries_[n];
    visit(e.left, d + 1);
    e.path = prefix + e.name;
    if ((e.type == 1) && depth < 32) Walk(e.child, e.path + L"/", depth + 1);
    visit(e.right, d + 1);
  };
  visit(node, 0);
}

bool CfbReader::Open(const std::vector<uint8_t>& data) {
  data_ = &data;
  fat_.clear(); minifat_.clear(); entries_.clear(); ministream_.clear();
  if (!IsCfb(data)) return false;
  const uint8_t* h = data.data();
  uint16_t shift = U16At(h + 0x1E), mshift = U16At(h + 0x20);
  if (shift != 9 && shift != 12) return false;
  if (mshift != 6) return false;
  secSize_ = 1u << shift;
  miniSize_ = 1u << mshift;
  cutoff_ = U32At(h + 0x38);
  if (cutoff_ == 0 || cutoff_ > 0x100000) cutoff_ = 4096;
  uint32_t nFat = U32At(h + 0x2C), firstDir = U32At(h + 0x30), firstMini = U32At(h + 0x3C), nMini = U32At(h + 0x40);
  uint32_t firstDifat = U32At(h + 0x44), nDifat = U32At(h + 0x48);
  // DIFAT: 109 entries in the header, then a chain of DIFAT sectors.
  std::vector<uint32_t> fatSecs;
  for (int i = 0; i < 109 && fatSecs.size() < nFat; i++) {
    uint32_t s = U32At(h + 0x4C + i * 4);
    if (s == kFree || s == kEnd) break;
    fatSecs.push_back(s);
  }
  uint32_t ds = firstDifat;
  size_t per = secSize_ / 4 - 1;
  for (uint32_t k = 0; k < nDifat && ds != kEnd && ds != kFree && fatSecs.size() < nFat; k++) {
    std::vector<uint8_t> sec;
    if (!ReadSector(ds, sec)) break;
    for (size_t i = 0; i < per && fatSecs.size() < nFat; i++) {
      uint32_t s = U32At(&sec[i * 4]);
      if (s == kFree || s == kEnd) continue;
      fatSecs.push_back(s);
    }
    ds = U32At(&sec[per * 4]);
  }
  size_t maxSecs = data.size() / secSize_ + 1;
  for (uint32_t s : fatSecs) {
    std::vector<uint8_t> sec;
    if (!ReadSector(s, sec)) continue;
    for (size_t i = 0; i < secSize_ / 4; i++) fat_.push_back(U32At(&sec[i * 4]));
    if (fat_.size() > maxSecs * 2 + 1024) break;
  }
  if (fat_.empty()) return false;
  // directory
  std::vector<uint32_t> dirChain;
  if (!Chain(firstDir, dirChain, false) || dirChain.empty()) return false;
  std::vector<uint8_t> dir;
  for (uint32_t s : dirChain) ReadSector(s, dir);
  for (size_t off = 0; off + 128 <= dir.size(); off += 128) {
    const uint8_t* p = &dir[off];
    Entry e;
    int nl = U16At(p + 64);
    if (nl > 64) nl = 64;
    for (int i = 0; i + 1 < nl; i += 2) {
      wchar_t c = (wchar_t)U16At(p + i);
      if (!c) break;
      e.name += c;
    }
    e.type = p[66];
    auto sib = [](uint32_t v) { return v == kNoStream ? -1 : (int)v; };
    e.left = sib(U32At(p + 68));
    e.right = sib(U32At(p + 72));
    e.child = sib(U32At(p + 76));
    e.start = U32At(p + 116);
    e.size = (uint64_t)U32At(p + 120) | ((uint64_t)U32At(p + 124) << 32);
    if (secSize_ == 512) e.size &= 0xFFFFFFFFull;  // v3: high part may contain garbage
    entries_.push_back(e);
  }
  if (entries_.empty() || entries_[0].type != 5) return false;
  // mini FAT + mini stream
  std::vector<uint32_t> mchain;
  if (nMini && firstMini != kEnd && Chain(firstMini, mchain, false)) {
    std::vector<uint8_t> mf;
    for (uint32_t s : mchain) ReadSector(s, mf);
    for (size_t i = 0; i + 4 <= mf.size(); i += 4) minifat_.push_back(U32At(&mf[i]));
  }
  std::vector<uint32_t> rchain;
  if (entries_[0].size && Chain(entries_[0].start, rchain, false)) {
    for (uint32_t s : rchain) ReadSector(s, ministream_);
    if (ministream_.size() > entries_[0].size) ministream_.resize((size_t)entries_[0].size);
  }
  entries_[0].path = L"";
  Walk(entries_[0].child, L"", 0);
  return true;
}

int CfbReader::Find(const std::wstring& path) const {
  std::wstring up = Upper(path);
  for (size_t i = 1; i < entries_.size(); i++)
    if ((entries_[i].type == 2 || entries_[i].type == 1) && !entries_[i].path.empty() && Upper(entries_[i].path) == up) return (int)i;
  return -1;
}

bool CfbReader::Has(const std::wstring& path) const { return Find(path) >= 0; }

bool CfbReader::Read(const std::wstring& path, std::vector<uint8_t>& out) const {
  out.clear();
  int i = Find(path);
  if (i < 0 || entries_[i].type != 2) return false;
  const Entry& e = entries_[i];
  if (e.size == 0) return true;
  if (e.size > data_->size() * 2 + 65536) return false;  // corrupt size
  std::vector<uint32_t> ch;
  if (e.size < cutoff_) {
    if (!Chain(e.start, ch, true)) return false;
    out.reserve((size_t)e.size);
    for (uint32_t s : ch) {
      size_t off = (size_t)s * miniSize_;
      if (off >= ministream_.size()) return false;
      size_t n = std::min<size_t>(miniSize_, ministream_.size() - off);
      out.insert(out.end(), ministream_.begin() + off, ministream_.begin() + off + n);
      if (out.size() >= e.size) break;
    }
  } else {
    if (!Chain(e.start, ch, false)) return false;
    out.reserve((size_t)e.size);
    for (uint32_t s : ch) {
      if (!ReadSector(s, out)) return false;
      if (out.size() >= e.size) break;
    }
  }
  if (out.size() < e.size) return false;
  out.resize((size_t)e.size);
  return true;
}

std::vector<std::wstring> CfbReader::Streams() const {
  std::vector<std::wstring> v;
  for (size_t i = 1; i < entries_.size(); i++)
    if (entries_[i].type == 2 && !entries_[i].path.empty()) v.push_back(entries_[i].path);
  return v;
}

// ------------------------------------------------------------------ OfficeArt pictures

bool ParseOfficeArtBlip(const uint8_t* p, size_t n, std::vector<uint8_t>& img, std::string& ext, size_t* consumed) {
  if (n < 8) return false;
  uint16_t inst = U16At(p) >> 4, type = U16At(p + 2);
  uint32_t len = U32At(p + 4);
  if (consumed) *consumed = (size_t)std::min<uint64_t>((uint64_t)len + 8, n);
  if ((uint64_t)len + 8 > n) len = (uint32_t)(n - 8);
  const uint8_t* b = p + 8;
  if (type == 0xF007) {  // OfficeArtFBSE wrapping an embedded BLIP
    if (len < 36) return false;
    size_t cbName = b[33];
    size_t off = 36 + cbName;
    if (off + 8 > len) return false;
    return ParseOfficeArtBlip(b + off, len - off, img, ext, nullptr);
  }
  int uids = 1;
  switch (type) {
    case 0xF01E: uids = inst == 0x6E1 ? 2 : 1; ext = "png"; break;
    case 0xF01D: case 0xF02A: uids = (inst == 0x46B || inst == 0x6E3) ? 2 : 1; ext = "jpeg"; break;
    case 0xF01F: uids = inst == 0x7A9 ? 2 : 1; ext = "bmp"; break;
    default: return false;  // EMF / WMF / PICT / TIFF are not converted
  }
  size_t off = 16 * uids + 1;
  if (off >= len) return false;
  img.assign(b + off, b + len);
  if (ext == "bmp") {  // DIB -> BMP file
    if (img.size() < 40) return false;
    uint32_t biSize = U32At(&img[0]);
    uint16_t bits = U16At(&img[14]);
    uint32_t comp = U32At(&img[16]), used = U32At(&img[32]);
    uint32_t pal = used ? used : (bits <= 8 ? (1u << bits) : 0);
    uint32_t offBits = 14 + biSize + pal * 4 + ((comp == 3 && biSize == 40) ? 12 : 0);
    std::vector<uint8_t> h(14, 0);
    h[0] = 'B'; h[1] = 'M';
    Put32(h, 2, (uint32_t)(img.size() + 14));
    Put32(h, 10, offBits);
    img.insert(img.begin(), h.begin(), h.end());
  }
  return true;
}

// ------------------------------------------------------------------ writer

void CfbWriter::Add(const std::wstring& path, const std::vector<uint8_t>& data) { items_.push_back({path, data}); }

std::vector<uint8_t> CfbWriter::Finish() {
  const uint32_t S = 512, M = 64, kCut = 4096;
  struct Node { std::wstring name; int type; std::vector<int> kids; int left = -1, right = -1, child = -1; uint32_t start = kEnd; uint32_t size = 0; int item = -1; };
  std::vector<Node> nodes;
  nodes.push_back({L"Root Entry", 5});
  auto findOrAdd = [&](int parent, const std::wstring& name, int type) {
    for (int k : nodes[parent].kids)
      if (Upper(nodes[k].name) == Upper(name)) return k;
    nodes.push_back({name, type});
    int idx = (int)nodes.size() - 1;
    nodes[parent].kids.push_back(idx);
    return idx;
  };
  for (size_t i = 0; i < items_.size(); i++) {
    std::wstring p = items_[i].path;
    int parent = 0;
    size_t pos;
    while ((pos = p.find(L'/')) != std::wstring::npos) {
      parent = findOrAdd(parent, p.substr(0, pos), 1);
      p = p.substr(pos + 1);
    }
    int n = findOrAdd(parent, p, 2);
    nodes[n].item = (int)i;
    nodes[n].size = (uint32_t)items_[i].data.size();
  }
  // balanced sibling trees
  std::function<int(std::vector<int>&, int, int)> build = [&](std::vector<int>& v, int lo, int hi) -> int {
    if (lo > hi) return -1;
    int mid = (lo + hi) / 2;
    nodes[v[mid]].left = build(v, lo, mid - 1);
    nodes[v[mid]].right = build(v, mid + 1, hi);
    return v[mid];
  };
  for (auto& n : nodes) {
    std::vector<int> k = n.kids;
    std::sort(k.begin(), k.end(), [&](int a, int b) { return CfbLess(nodes[a].name, nodes[b].name); });
    n.child = build(k, 0, (int)k.size() - 1);
  }
  // mini stream
  std::vector<uint8_t> mini;
  std::vector<uint32_t> minifat;
  for (auto& n : nodes) {
    if (n.type != 2 || n.size == 0 || n.size >= kCut) continue;
    const auto& d = items_[n.item].data;
    uint32_t first = (uint32_t)(mini.size() / M);
    uint32_t cnt = (n.size + M - 1) / M;
    mini.insert(mini.end(), d.begin(), d.end());
    mini.resize((size_t)(first + cnt) * M, 0);
    for (uint32_t k = 0; k < cnt; k++) minifat.push_back(k + 1 < cnt ? first + k + 1 : kEnd);
    n.start = first;
  }
  auto secs = [&](size_t bytes) { return (uint32_t)((bytes + S - 1) / S); };
  uint32_t nDir = secs(nodes.size() * 128);
  uint32_t nMiniFat = secs(minifat.size() * 4);
  uint32_t nMini = secs(mini.size());
  uint32_t nBig = 0;
  for (auto& n : nodes) if (n.type == 2 && n.size >= kCut) nBig += secs(n.size);
  uint32_t content = nDir + nMiniFat + nMini + nBig;
  uint32_t nFat = 1;
  while (nFat * (S / 4) < content + nFat) nFat++;
  if (nFat > 109) return {};
  std::vector<uint32_t> fat(nFat * (S / 4), kFree);
  uint32_t next = 0;
  for (uint32_t i = 0; i < nFat; i++) fat[next++] = kFatSec;
  auto alloc = [&](uint32_t count) -> uint32_t {
    if (!count) return kEnd;
    uint32_t first = next;
    for (uint32_t k = 0; k < count; k++) { fat[next] = k + 1 < count ? next + 1 : kEnd; next++; }
    return first;
  };
  uint32_t dirStart = alloc(nDir), mfStart = alloc(nMiniFat), msStart = alloc(nMini);
  nodes[0].start = mini.empty() ? kEnd : msStart;
  nodes[0].size = (uint32_t)mini.size();
  for (auto& n : nodes)
    if (n.type == 2 && n.size >= kCut) n.start = alloc(secs(n.size));
  std::vector<uint8_t> out((size_t)(1 + next) * S, 0);
  // header
  memcpy(out.data(), kSig, 8);
  Put16(out, 0x18, 0x3E);
  Put16(out, 0x1A, 3);
  Put16(out, 0x1C, 0xFFFE);
  Put16(out, 0x1E, 9);
  Put16(out, 0x20, 6);
  Put32(out, 0x2C, nFat);
  Put32(out, 0x30, dirStart);
  Put32(out, 0x38, kCut);
  Put32(out, 0x3C, nMiniFat ? mfStart : kEnd);
  Put32(out, 0x40, nMiniFat);
  Put32(out, 0x44, kEnd);
  Put32(out, 0x48, 0);
  for (int i = 0; i < 109; i++) Put32(out, 0x4C + i * 4, i < (int)nFat ? (uint32_t)i : kFree);
  auto secOff = [&](uint32_t s) { return (size_t)(s + 1) * S; };
  for (size_t i = 0; i < fat.size(); i++) Put32(out, secOff(0) + i * 4, fat[i]);
  // directory
  for (size_t i = 0; i < nDir * (S / 128); i++) {
    size_t o = secOff(dirStart) + i * 128;
    if (i >= nodes.size()) { Put32(out, o + 68, kNoStream); Put32(out, o + 72, kNoStream); Put32(out, o + 76, kNoStream); continue; }
    const Node& n = nodes[i];
    size_t nl = std::min<size_t>(n.name.size(), 31);
    for (size_t k = 0; k < nl; k++) Put16(out, o + k * 2, (uint16_t)n.name[k]);
    Put16(out, o + 64, (uint16_t)((nl + 1) * 2));
    out[o + 66] = (uint8_t)n.type;
    out[o + 67] = 1;  // black
    Put32(out, o + 68, n.left < 0 ? kNoStream : (uint32_t)n.left);
    Put32(out, o + 72, n.right < 0 ? kNoStream : (uint32_t)n.right);
    Put32(out, o + 76, n.child < 0 ? kNoStream : (uint32_t)n.child);
    Put32(out, o + 116, n.type == 1 ? 0 : (n.size ? n.start : kEnd));
    Put32(out, o + 120, n.type == 1 ? 0 : n.size);
  }
  for (size_t i = 0; i < minifat.size(); i++) Put32(out, secOff(mfStart) + i * 4, minifat[i]);
  for (size_t i = minifat.size(); i < nMiniFat * (S / 4); i++) Put32(out, secOff(mfStart) + i * 4, kFree);
  if (!mini.empty()) memcpy(&out[secOff(msStart)], mini.data(), mini.size());
  for (auto& n : nodes)
    if (n.type == 2 && n.size >= kCut) memcpy(&out[secOff(n.start)], items_[n.item].data.data(), n.size);
  return out;
}

}  // namespace qcsd
