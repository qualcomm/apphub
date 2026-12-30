// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// Word 97-2003 (.doc) and .wps binary document import (MS-DOC): FIB, piece table,
// character (CHPX) and paragraph (PAPX) formatting from the FKPs, the style sheet with
// inheritance, the font table, lists (bullets / numbering), tables, inline pictures,
// fields (results shown), page size and margins of the first section.
#include "docmodel.h"
#include "../common/cfb.h"
#include "../common/gfx.h"
#include <algorithm>
#include <cstring>
#include <map>

namespace qcsd {

namespace {

uint16_t R16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
uint32_t R32(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

struct Span { const uint8_t* p = nullptr; size_t n = 0; };

// Size of a sprm operand (MS-DOC 2.2.5.1).
size_t SprmOperandSize(uint16_t sprm, const uint8_t* op, size_t left) {
  switch (sprm >> 13) {
    case 0: case 1: return 1;
    case 2: case 4: case 5: return 2;
    case 3: return 4;
    case 7: return 3;
    default:
      if (sprm == 0xD608 || sprm == 0xD606) return left >= 2 ? (size_t)R16(op) + 1 : left;  // sprmTDefTable(10)
      if (sprm == 0xC615 && left >= 1 && op[0] == 255) {  // sprmPChgTabs with tbdDelClose
        if (left < 2) return left;
        size_t cDel = op[1];
        size_t at = 2 + cDel * 4;
        if (at >= left) return left;
        size_t cAdd = op[at];
        return at + 1 + cAdd * 3;
      }
      return left >= 1 ? (size_t)op[0] + 1 : left;
  }
}

template <class F>
void ForSprms(const uint8_t* p, size_t n, F f) {
  size_t i = 0;
  while (i + 2 <= n) {
    uint16_t sprm = R16(p + i);
    i += 2;
    size_t sz = SprmOperandSize(sprm, p + i, n - i);
    if (i + sz > n) break;
    f(sprm, p + i, sz);
    i += sz;
  }
}

COLORREF IcoColor(int ico) {
  static const COLORREF t[] = {RGB(0, 0, 0), RGB(0, 0, 0), RGB(0, 0, 255), RGB(0, 255, 255), RGB(0, 255, 0), RGB(255, 0, 255), RGB(255, 0, 0),
                               RGB(255, 255, 0), RGB(255, 255, 255), RGB(0, 0, 128), RGB(0, 128, 128), RGB(0, 128, 0), RGB(128, 0, 128),
                               RGB(128, 0, 0), RGB(128, 128, 0), RGB(128, 128, 128), RGB(192, 192, 192)};
  return ico >= 0 && ico < 17 ? t[ico] : 0;
}

struct CharState {
  RunProps p;
  int ftc = -1, ftcFE = -1;
  bool vanish = false, spec = false, ole = false, data = false;
  int picLoc = -1;
  int istd = -1;
};

struct ParaState {
  Para p;
  bool inTable = false, ttp = false, innerTtp = false, innerCell = false;
  int itap = 0, ilfo = 0, ilvl = 0, outLvl = 9;
  std::vector<int> cellWidths;
};

struct Style {
  int sti = 0, stk = 1, base = 0x0FFF;
  std::vector<uint8_t> papx, chpx;
  std::wstring name;
};

class DocReader {
 public:
  bool Read(const bytes& data, Doc& doc, std::wstring* err);

 private:
  bool Fail(std::wstring* err, const wchar_t* en, const wchar_t* zh) { if (err) *err = tr(en, zh); return false; }
  Span FcLcb(int idx) const {
    Span s;
    if (154 + idx * 8 + 8 > (size_t)fibEnd_ || idx >= cbRgFcLcb_) return s;
    uint32_t fc = R32(&wd_[154 + idx * 8]), lcb = R32(&wd_[154 + idx * 8 + 4]);
    if (lcb == 0 || (uint64_t)fc + lcb > tbl_.size()) return s;
    s.p = &tbl_[fc];
    s.n = lcb;
    return s;
  }
  void ApplyChar(CharState& cs, const uint8_t* g, size_t n, const CharState& styleBase);
  void ApplyPara(ParaState& ps, const uint8_t* g, size_t n);
  void ResolveStyle(int istd, ParaState& ps, CharState& cs, int depth = 0);
  void LoadStyles();
  void LoadFonts();
  void LoadLists();
  void LoadFkps();
  bool LoadPieces();
  int FcOfCp(uint32_t cp, bool* compressed) const;
  wchar_t CharAtCp(uint32_t cp) const;
  bool Picture(int fc, Run& run);
  std::wstring FontName(int ftc) const { return ftc >= 0 && ftc < (int)fonts_.size() ? fonts_[ftc] : L""; }

  bytes wd_, tbl_, data_;
  int fibEnd_ = 0, cbRgFcLcb_ = 0;
  struct Piece { uint32_t cp1, cp2, fc; bool compressed; std::vector<uint8_t> grpprl; };
  std::vector<Piece> pieces_;
  std::vector<std::vector<uint8_t>> prcs_;
  struct FkpRun { uint32_t fc1, fc2; std::vector<uint8_t> grpprl; int istd; };
  std::vector<FkpRun> chpx_, papx_;
  std::vector<Style> styles_;
  std::vector<std::wstring> fonts_;
  int defFtc_ = 0;
  struct Lst { int32_t lsid; bool simple; std::vector<int> nfc; };
  std::vector<Lst> lsts_;
  std::vector<int32_t> lfoLsid_;
  std::map<int, std::pair<ParaState, CharState>> styleCache_;
};

void DocReader::ApplyChar(CharState& cs, const uint8_t* g, size_t n, const CharState& sb) {
  auto toggle = [](bool& v, uint8_t op, bool styleVal) {
    if (op == 0) v = false;
    else if (op == 1) v = true;
    else if (op == 0x80) v = styleVal;
    else if (op == 0x81) v = !styleVal;
  };
  ForSprms(g, n, [&](uint16_t s, const uint8_t* o, size_t sz) {
    switch (s) {
      case 0x0835: toggle(cs.p.b, o[0], sb.p.b); break;
      case 0x0836: toggle(cs.p.i, o[0], sb.p.i); break;
      case 0x0837: toggle(cs.p.strike, o[0], sb.p.strike); break;
      case 0x2A53: { bool d = false; toggle(d, o[0], false); if (d) cs.p.strike = true; break; }
      case 0x083C: toggle(cs.vanish, o[0], sb.vanish); break;
      case 0x0855: cs.spec = o[0] != 0; break;
      case 0x080A: cs.ole = o[0] != 0; break;
      case 0x0806: cs.data = o[0] != 0; break;
      case 0x6A03: if (sz >= 4) cs.picLoc = (int)R32(o); break;
      case 0x2A3E: cs.p.u = o[0] != 0; break;
      case 0x4A43: if (sz >= 2) cs.p.halfPt = R16(o); break;
      case 0x2A42: cs.p.color = o[0] == 0 ? -1 : (int)IcoColor(o[0]); break;
      case 0x6870: if (sz >= 4) cs.p.color = o[3] == 0xFF ? -1 : (int)RGB(o[0], o[1], o[2]); break;
      case 0x2A0C: cs.p.highlight = o[0] == 0 ? -1 : (int)IcoColor(o[0]); break;
      case 0x4A4F: if (sz >= 2) cs.ftc = R16(o); break;
      case 0x4A50: if (sz >= 2) cs.ftcFE = R16(o); break;
      case 0x2A48: cs.p.sup = o[0] == 1; cs.p.sub = o[0] == 2; break;
      case 0x4A30: if (sz >= 2) cs.istd = R16(o); break;
    }
  });
}

void DocReader::ApplyPara(ParaState& ps, const uint8_t* g, size_t n) {
  ForSprms(g, n, [&](uint16_t s, const uint8_t* o, size_t sz) {
    int16_t v = sz >= 2 ? (int16_t)R16(o) : 0;
    switch (s) {
      case 0x2403: case 0x2461: ps.p.align = o[0] == 1 ? 1 : o[0] == 2 ? 2 : (o[0] == 3 || o[0] == 4 || o[0] == 5) ? 3 : 0; break;
      case 0x840F: case 0x845E: ps.p.indent = v; break;
      case 0x8411: case 0x8460: ps.p.first = v; break;
      case 0xA413: ps.p.before = (uint16_t)v; break;
      case 0xA414: ps.p.after = (uint16_t)v; break;
      case 0x6412: if (sz >= 4) { int16_t line = (int16_t)R16(o), mult = (int16_t)R16(o + 2); ps.p.line = mult ? std::max<int>(120, line) : 240; } break;
      case 0x260A: ps.ilvl = o[0]; break;
      case 0x460B: ps.ilfo = (int16_t)R16(o); break;
      case 0x2416: ps.inTable = o[0] != 0; if (ps.inTable && ps.itap == 0) ps.itap = 1; break;
      case 0x2417: ps.ttp = o[0] != 0; break;
      case 0x6649: if (sz >= 4) { ps.itap = (int)R32(o); ps.inTable = ps.itap > 0; } break;
      case 0x244B: ps.innerCell = o[0] != 0; break;
      case 0x244C: ps.innerTtp = o[0] != 0; break;
      case 0x2640: ps.outLvl = o[0]; break;
      case 0xD608: {  // sprmTDefTable: cell boundaries
        if (sz < 3) break;
        int itc = o[2];
        if (3 + (itc + 1) * 2 > sz) break;
        ps.cellWidths.clear();
        for (int k = 0; k < itc; k++) ps.cellWidths.push_back((int16_t)R16(o + 3 + (k + 1) * 2) - (int16_t)R16(o + 3 + k * 2));
        break;
      }
    }
  });
}

void DocReader::ResolveStyle(int istd, ParaState& ps, CharState& cs, int depth) {
  if (istd < 0 || istd >= (int)styles_.size() || depth > 12) return;
  auto it = styleCache_.find(istd);
  if (it != styleCache_.end() && depth == 0) { ps = it->second.first; cs = it->second.second; return; }
  const Style& st = styles_[istd];
  if (st.base != 0x0FFF && st.base != istd) ResolveStyle(st.base, ps, cs, depth + 1);
  if (!st.papx.empty()) ApplyPara(ps, st.papx.data(), st.papx.size());
  CharState base = cs;
  if (!st.chpx.empty()) ApplyChar(cs, st.chpx.data(), st.chpx.size(), base);
  if (depth == 0) styleCache_[istd] = {ps, cs};
}

void DocReader::LoadStyles() {
  Span s = FcLcb(1);
  if (!s.p || s.n < 4) return;
  size_t cbStshi = R16(s.p);
  if (2 + cbStshi > s.n || cbStshi < 4) return;
  const uint8_t* shi = s.p + 2;
  int cstd = R16(shi), cbBase = R16(shi + 2);
  if (cbStshi >= 14) defFtc_ = R16(shi + 8);  // rgftcStandardChpStsh[0]
  size_t pos = 2 + cbStshi;
  for (int i = 0; i < cstd && pos + 2 <= s.n; i++) {
    size_t cb = R16(s.p + pos);
    pos += 2;
    Style st;
    if (cb && pos + cb <= s.n && cb >= (size_t)cbBase) {
      const uint8_t* d = s.p + pos;
      st.sti = R16(d) & 0x0FFF;
      st.stk = R16(d + 2) & 0x000F;
      st.base = R16(d + 2) >> 4;
      int cupx = R16(d + 4) & 0x000F;
      size_t q = cbBase;
      if (q + 2 <= cb) {
        size_t cch = R16(d + q);
        q += 2;
        for (size_t k = 0; k < cch && q + 2 <= cb; k++, q += 2) st.name += (wchar_t)R16(d + q);
        q += 2;  // terminating zero
      }
      for (int u = 0; u < cupx && q + 2 <= cb; u++) {
        size_t cbUpx = R16(d + q);
        q += 2;
        if (q + cbUpx > cb) break;
        const uint8_t* up = d + q;
        if (st.stk == 1 && u == 0) { if (cbUpx >= 2) st.papx.assign(up + 2, up + cbUpx); }  // UpxPapx: istd + grpprl
        else if ((st.stk == 1 && u == 1) || (st.stk == 2 && u == 0)) st.chpx.assign(up, up + cbUpx);
        q += cbUpx;
        if (q & 1) q++;
      }
    } else st.base = 0x0FFF;
    styles_.push_back(std::move(st));
    pos += cb;
  }
}

void DocReader::LoadFonts() {
  Span s = FcLcb(15);
  if (!s.p || s.n < 4) return;
  int cnt = R16(s.p);
  size_t pos = 4;
  if (cnt == 0xFFFF) return;  // extended (unicode) STTB is not used for the font table
  for (int i = 0; i < cnt && pos < s.n; i++) {
    size_t cb = s.p[pos];
    const uint8_t* f = s.p + pos + 1;
    std::wstring name;
    if (pos + 1 + cb <= s.n && cb > 39)
      for (size_t k = 39; k + 1 < cb; k += 2) {
        wchar_t c = (wchar_t)R16(f + k);
        if (!c) break;
        name += c;
      }
    fonts_.push_back(name);
    pos += 1 + cb;
  }
}

void DocReader::LoadLists() {
  Span s = FcLcb(73);
  if (s.p && s.n >= 2) {
    int c = (int16_t)R16(s.p);
    size_t pos = 2;
    for (int i = 0; i < c && pos + 28 <= s.n; i++, pos += 28) {
      Lst l;
      l.lsid = (int32_t)R32(s.p + pos);
      l.simple = (s.p[pos + 26] & 1) != 0;
      lsts_.push_back(l);
    }
    // LVL records follow in the table stream right after the PlfLst
    for (auto& l : lsts_) {
      int levels = l.simple ? 1 : 9;
      for (int k = 0; k < levels; k++) {
        if ((size_t)(s.p - tbl_.data()) + pos + 28 > tbl_.size()) return;
        const uint8_t* v = s.p + pos;
        l.nfc.push_back(v[4]);
        size_t cbChpx = v[24], cbPapx = v[25];
        pos += 28 + cbPapx + cbChpx;
        if ((size_t)(s.p - tbl_.data()) + pos + 2 > tbl_.size()) return;
        size_t cch = R16(s.p + pos);
        pos += 2 + cch * 2;
      }
    }
  }
  Span f = FcLcb(74);
  if (f.p && f.n >= 4) {
    uint32_t c = R32(f.p);
    for (uint32_t i = 0; i < c && 4 + (i + 1) * 16 <= f.n; i++) lfoLsid_.push_back((int32_t)R32(f.p + 4 + i * 16));
  }
}

void DocReader::LoadFkps() {
  for (int kind = 0; kind < 2; kind++) {
    Span s = FcLcb(kind == 0 ? 12 : 13);
    if (!s.p || s.n < 8) continue;
    size_t n = (s.n - 4) / 8;
    for (size_t i = 0; i < n; i++) {
      uint32_t pn = R32(s.p + (n + 1) * 4 + i * 4) & 0x3FFFFF;
      size_t off = (size_t)pn * 512;
      if (off + 512 > wd_.size()) continue;
      const uint8_t* pg = &wd_[off];
      int cnt = wd_.at(off + 511);
      for (int k = 0; k < cnt; k++) {
        if ((size_t)(k + 1) * 4 + 4 > 511) break;
        FkpRun r;
        r.fc1 = R32(pg + k * 4);
        r.fc2 = R32(pg + (k + 1) * 4);
        r.istd = 0;
        if (kind == 0) {
          size_t bo = (size_t)pg[(cnt + 1) * 4 + k] * 2;
          if (bo && bo < 511) {
            size_t cb = pg[bo];
            if (bo + 1 + cb <= 511) r.grpprl.assign(pg + bo + 1, pg + bo + 1 + cb);
          }
          chpx_.push_back(std::move(r));
        } else {
          size_t bo = (size_t)pg[(cnt + 1) * 4 + k * 13] * 2;
          if (bo && bo < 511) {
            size_t cb = pg[bo];
            size_t start = bo + 1, len;
            if (cb == 0) { if (bo + 1 >= 511) continue; cb = pg[bo + 1]; start = bo + 2; len = cb * 2; }
            else len = cb * 2 - 1;
            if (start + len <= 512 && len >= 2) {
              r.istd = R16(pg + start);
              r.grpprl.assign(pg + start + 2, pg + start + len);
            }
          }
          papx_.push_back(std::move(r));
        }
      }
    }
  }
  auto byFc = [](const FkpRun& a, const FkpRun& b) { return a.fc1 < b.fc1; };
  std::sort(chpx_.begin(), chpx_.end(), byFc);
  std::sort(papx_.begin(), papx_.end(), byFc);
}

bool DocReader::LoadPieces() {
  Span s = FcLcb(33);
  if (!s.p) return false;
  size_t pos = 0;
  while (pos < s.n) {
    uint8_t t = s.p[pos];
    if (t == 1) {  // Prc
      if (pos + 3 > s.n) return false;
      size_t cb = (int16_t)R16(s.p + pos + 1);
      if (pos + 3 + cb > s.n) return false;
      prcs_.emplace_back(s.p + pos + 3, s.p + pos + 3 + cb);
      pos += 3 + cb;
    } else if (t == 2) {  // Pcdt
      if (pos + 5 > s.n) return false;
      size_t lcb = R32(s.p + pos + 1);
      const uint8_t* pl = s.p + pos + 5;
      if (pos + 5 + lcb > s.n || lcb < 4) return false;
      size_t n = (lcb - 4) / 12;
      for (size_t i = 0; i < n; i++) {
        Piece pc;
        pc.cp1 = R32(pl + i * 4);
        pc.cp2 = R32(pl + (i + 1) * 4);
        const uint8_t* pcd = pl + (n + 1) * 4 + i * 8;
        uint32_t fc = R32(pcd + 2);
        pc.compressed = (fc & 0x40000000) != 0;
        pc.fc = pc.compressed ? (fc & 0x3FFFFFFF) / 2 : (fc & 0x3FFFFFFF);
        uint16_t prm = R16(pcd + 6);
        if (prm & 1) {
          size_t ix = prm >> 1;
          if (ix < prcs_.size()) pc.grpprl = prcs_[ix];
        }
        pieces_.push_back(std::move(pc));
      }
      return !pieces_.empty();
    } else return false;
  }
  return false;
}

int DocReader::FcOfCp(uint32_t cp, bool* compressed) const {
  for (const Piece& p : pieces_)
    if (cp >= p.cp1 && cp < p.cp2) {
      *compressed = p.compressed;
      return (int)(p.fc + (cp - p.cp1) * (p.compressed ? 1 : 2));
    }
  return -1;
}

bool DocReader::Picture(int fc, Run& run) {
  if (fc < 0 || (size_t)fc + 68 > data_.size()) return false;
  const uint8_t* p = &data_[fc];
  uint32_t lcb = R32(p);
  uint16_t cbHeader = R16(p + 4);
  if (lcb < cbHeader || (size_t)fc + lcb > data_.size() || cbHeader < 68) return false;
  int mm = (int16_t)R16(p + 6);
  int dxa = (int16_t)R16(p + 28), dya = (int16_t)R16(p + 30);
  int mx = R16(p + 32), my = R16(p + 34);
  size_t pos = cbHeader;
  if (mm == 0x66) pos += 1 + p[pos];
  bytes img;
  std::string ext;
  while (pos + 8 <= lcb) {
    uint16_t type = R16(p + pos + 2);
    uint32_t len = R32(p + pos + 4);
    if (type == 0xF007 || (type >= 0xF018 && type <= 0xF117)) {
      if (ParseOfficeArtBlip(p + pos, lcb - pos, img, ext)) break;
    }
    pos += 8 + (size_t)len;
  }
  if (img.empty()) return false;
  if (ext == "bmp") {
    auto bmp = LoadImageBytes(img);
    bytes png;
    if (!bmp || !EncodeImage(bmp.get(), L"image/png", png)) return false;
    img = std::move(png);
    ext = "png";
  }
  run.image = std::move(img);
  run.imageExt = ext;
  run.imgW = std::max(1, dxa * (mx ? mx : 1000) / 1000);
  run.imgH = std::max(1, dya * (my ? my : 1000) / 1000);
  if (dxa <= 0 || dya <= 0) {
    int w = 0, h = 0;
    if (PngSize(run.image, w, h)) { run.imgW = w * 15; run.imgH = h * 15; }
    else { run.imgW = 2880; run.imgH = 2160; }
  }
  return true;
}

bool DocReader::Read(const bytes& data, Doc& doc, std::wstring* err) {
  CfbReader cfb;
  if (!cfb.Open(data)) return Fail(err, L"The file is not a valid Word 97-2003 document (damaged OLE container).", L"文件不是有效的 Word 97-2003 文档（OLE 容器已损坏）。");
  if (!cfb.Read(L"WordDocument", wd_) || wd_.size() < 154 + 34 * 8)
    return Fail(err, L"The file does not contain a Word document stream.", L"文件中没有 Word 文档数据流。");
  if (R16(&wd_[0]) != 0xA5EC) return Fail(err, L"The Word document stream is damaged.", L"Word 文档数据流已损坏。");
  int nFib = R16(wd_.data() + 2);
  uint16_t flags = R16(wd_.data() + 0x0A);
  if (nFib < 0xC1)
    return Fail(err, L"This document uses the Word 6.0/95 format, which is not supported. Open it in a word processor and save it as .docx or .doc (97-2003).",
                L"此文档是 Word 6.0/95 格式，不受支持。请在文字处理软件中另存为 .docx 或 .doc（97-2003）。");
  if (flags & 0x0100) return Fail(err, L"This document is password-protected (encrypted) and cannot be opened.", L"此文档受密码保护（已加密），无法打开。");
  std::wstring tname = (flags & 0x0200) ? L"1Table" : L"0Table";
  if (!cfb.Read(tname, tbl_)) return Fail(err, L"The document table stream is missing.", L"缺少文档表数据流。");
  cfb.Read(L"Data", data_);
  int csw = R16(wd_.data() + 32);
  size_t lwPos = 34 + csw * 2;
  if (lwPos + 2 > wd_.size()) return Fail(err, L"The Word document stream is damaged.", L"Word 文档数据流已损坏。");
  int cslw = R16(&wd_[lwPos]);
  size_t lw = lwPos + 2;
  uint32_t ccpText = R32(&wd_[lw + 12]);
  size_t fcPos = lw + cslw * 4;
  cbRgFcLcb_ = R16(&wd_[fcPos]);
  // FcLcb() assumes the blob starts at 154 (csw = 14, cslw = 22 for every Word 97+ file)
  if (fcPos != 152) return Fail(err, L"Unsupported Word file layout.", L"不支持的 Word 文件结构。");
  fibEnd_ = (int)std::min<size_t>(wd_.size(), 154 + (size_t)cbRgFcLcb_ * 8);
  if (!LoadPieces()) return Fail(err, L"The document text (piece table) could not be read.", L"无法读取文档文本（片段表）。");
  LoadStyles();
  LoadFonts();
  LoadLists();
  LoadFkps();
  if (defFtc_ >= 0 && defFtc_ < (int)fonts_.size() && !fonts_[defFtc_].empty()) doc.defFont = fonts_[defFtc_];
  // Normal style size
  {
    ParaState ps;
    CharState cs;
    ResolveStyle(0, ps, cs);
    if (cs.p.halfPt > 0) doc.defHalfPt = cs.p.halfPt;
    if (cs.ftc >= 0 && !FontName(cs.ftc).empty()) doc.defFont = FontName(cs.ftc);
  }
  // section: page size / margins
  {
    Span s = FcLcb(6);
    if (s.p && s.n >= 4 + 12) {
      size_t nSed = (s.n - 4) / 16;
      uint32_t fcSepx = R32(s.p + (nSed + 1) * 4 + 2);
      if (fcSepx != 0xFFFFFFFF && (size_t)fcSepx + 2 <= wd_.size()) {
        size_t cb = R16(&wd_[fcSepx]);
        if (fcSepx + 2 + cb <= wd_.size())
          ForSprms(&wd_[fcSepx + 2], cb, [&](uint16_t sp, const uint8_t* o, size_t sz) {
            if (sz < 2) return;
            int v = R16(o);
            switch (sp) {
              case 0xB01F: doc.pageW = v; break;
              case 0xB020: doc.pageH = v; break;
              case 0xB021: doc.marL = v; break;
              case 0xB022: doc.marR = v; break;
              case 0x9023: doc.marT = std::abs((int16_t)v); break;
              case 0x9024: doc.marB = std::abs((int16_t)v); break;
            }
          });
      }
    }
  }
  // ---------------- text walk
  struct RawRun { std::wstring text; int chpx; int piece; bool pic; int picFc; bool pageBreak; };
  std::vector<RawRun> raw;
  std::vector<int> fieldStack;  // 0 = instructions, 1 = result
  Block table;
  table.table = true;
  TRow row;
  TCell cell;
  bool tableOpen = false;
  auto flushTable = [&]() {
    if (!tableOpen) return;
    if (!cell.paras.empty() || !row.cells.empty()) {
      if (!cell.paras.empty()) row.cells.push_back(cell);
      if (!row.cells.empty()) table.rows.push_back(row);
    }
    if (!table.rows.empty()) doc.blocks.push_back(table);
    table = Block();
    table.table = true;
    row = TRow();
    cell = TCell();
    tableOpen = false;
  };
  auto findRun = [](const std::vector<FkpRun>& v, uint32_t fc) -> int {
    size_t lo = 0, hi = v.size();
    while (lo < hi) {
      size_t mid = (lo + hi) / 2;
      if (v[mid].fc1 <= fc) lo = mid + 1; else hi = mid;
    }
    if (lo == 0) return -1;
    const FkpRun& r = v[lo - 1];
    return fc < r.fc2 ? (int)(lo - 1) : -1;
  };
  auto endPara = [&](uint32_t markFc, wchar_t mark) {
    int pi = findRun(papx_, markFc);
    ParaState ps;
    CharState sc;
    int istd = pi >= 0 ? papx_[pi].istd : 0;
    ResolveStyle(istd, ps, sc);
    ps.p.runs.clear();
    if (pi >= 0) ApplyPara(ps, papx_[pi].grpprl.data(), papx_[pi].grpprl.size());
    Para para = ps.p;
    if (istd >= 0 && istd < (int)styles_.size()) {
      int sti = styles_[istd].sti;
      if (sti >= 1 && sti <= 9) para.heading = std::min(sti, 6);
      else if (sti == 62) para.heading = 10;
    }
    if (para.heading == 0 && ps.outLvl < 6 && istd != 0) para.heading = ps.outLvl + 1;
    if (ps.ilfo > 0 && ps.ilfo <= (int)lfoLsid_.size()) {
      int32_t lsid = lfoLsid_[ps.ilfo - 1];
      int nfc = 0;
      for (auto& l : lsts_)
        if (l.lsid == lsid) { nfc = ps.ilvl < (int)l.nfc.size() ? l.nfc[ps.ilvl] : (l.nfc.empty() ? 0 : l.nfc[0]); break; }
      para.list = nfc == 23 ? 1 : 2;
      para.listLevel = ps.ilvl;
      para.numId = ps.ilfo;
    }
    // runs
    for (auto& rr : raw) {
      Run run;
      CharState cs = sc;
      if (rr.chpx >= 0) {
        const auto& g = chpx_[rr.chpx].grpprl;
        // character style first, then direct formatting
        CharState probe;
        ApplyChar(probe, g.data(), g.size(), sc);
        if (probe.istd > 0 && probe.istd < (int)styles_.size() && styles_[probe.istd].stk == 2) {
          ParaState dummy;
          CharState styleCs = sc;
          const Style& st = styles_[probe.istd];
          if (!st.chpx.empty()) ApplyChar(styleCs, st.chpx.data(), st.chpx.size(), sc);
          cs = styleCs;
        }
        ApplyChar(cs, g.data(), g.size(), sc);
      }
      if (rr.piece >= 0 && !pieces_[rr.piece].grpprl.empty()) ApplyChar(cs, pieces_[rr.piece].grpprl.data(), pieces_[rr.piece].grpprl.size(), sc);
      if (cs.vanish) continue;
      std::wstring fn = FontName(cs.ftc);
      run.p = cs.p;
      if (!fn.empty() && fn != doc.defFont) run.p.font = fn;
      else run.p.font.clear();
      if (run.p.halfPt == doc.defHalfPt && para.heading == 0) run.p.halfPt = 0;
      if (rr.pic) {
        if (!Picture(cs.picLoc >= 0 ? cs.picLoc : rr.picFc, run)) continue;
      } else if (rr.pageBreak) {
        run.pageBreak = true;
      } else run.text = rr.text;
      // merge with the previous run when the formatting is identical
      if (!para.runs.empty() && run.image.empty() && !run.pageBreak && para.runs.back().image.empty() && !para.runs.back().pageBreak &&
          para.runs.back().p == run.p)
        para.runs.back().text += run.text;
      else para.runs.push_back(std::move(run));
    }
    raw.clear();
    bool inTable = ps.inTable || ps.itap > 0;
    if (inTable && ps.itap <= 1) {
      tableOpen = true;
      if (ps.ttp) {  // row end mark
        if (!cell.paras.empty()) { row.cells.push_back(cell); cell = TCell(); }
        for (size_t k = 0; k < row.cells.size() && k < ps.cellWidths.size(); k++) row.cells[k].width = std::max(0, ps.cellWidths[k]);
        if (!row.cells.empty()) table.rows.push_back(row);
        row = TRow();
        return;
      }
      cell.paras.push_back(para);
      if (mark == 0x07) { row.cells.push_back(cell); cell = TCell(); }
      return;
    }
    if (inTable && ps.itap > 1) {  // nested tables are flattened into the outer cell
      tableOpen = true;
      if (ps.innerTtp) return;
      cell.paras.push_back(para);
      return;
    }
    flushTable();
    Block b;
    b.para = para;
    doc.blocks.push_back(b);
  };
  int curChpx = -2;
  int curPiece = -1;
  for (size_t pi = 0; pi < pieces_.size(); pi++) {
    const Piece& pc = pieces_[pi];
    if (pc.cp1 >= ccpText) break;
    uint32_t cpEnd = std::min(pc.cp2, ccpText);
    for (uint32_t cp = pc.cp1; cp < cpEnd; cp++) {
      uint32_t fc = pc.fc + (cp - pc.cp1) * (pc.compressed ? 1 : 2);
      if (fc + (pc.compressed ? 1 : 2) > wd_.size()) break;
      wchar_t ch;
      if (pc.compressed) {
        char b = (char)wd_[fc];
        wchar_t w = 0;
        MultiByteToWideChar(1252, 0, &b, 1, &w, 1);
        ch = w;
      } else ch = (wchar_t)R16(&wd_[fc]);
      // fields
      if (ch == 0x13) { fieldStack.push_back(0); continue; }
      if (ch == 0x14) { if (!fieldStack.empty()) fieldStack.back() = 1; continue; }
      if (ch == 0x15) { if (!fieldStack.empty()) fieldStack.pop_back(); continue; }
      bool hidden = false;
      for (int f : fieldStack) if (f == 0) hidden = true;
      if (ch == 0x0D || ch == 0x07) {
        endPara(fc, ch);
        curChpx = -2;
        continue;
      }
      if (hidden) continue;
      int ci = findRun(chpx_, fc);
      if (ch == 0x01 || ch == 0x08) {
        if (ch == 0x01) raw.push_back({L"", ci, (int)pi, true, -1, false});
        curChpx = -2;
        continue;
      }
      if (ch == 0x0C) { raw.push_back({L"", ci, (int)pi, false, -1, true}); curChpx = -2; continue; }
      if (ch == 0x0B) ch = L'\v';
      else if (ch == 0x1E) ch = L'-';
      else if (ch == 0x1F || ch == 0x02 || ch == 0x05 || ch == 0x03 || ch == 0x04) continue;
      else if (ch == 0xA0) ch = 0xA0;
      else if (ch < 0x20 && ch != L'\t') continue;
      if (ci != curChpx || (int)pi != curPiece || raw.empty() || raw.back().pic || raw.back().pageBreak) {
        raw.push_back({std::wstring(1, ch), ci, (int)pi, false, -1, false});
        curChpx = ci;
        curPiece = (int)pi;
      } else raw.back().text += ch;
    }
  }
  if (!raw.empty()) endPara(0xFFFFFFFF, 0x0D);
  flushTable();
  if (doc.blocks.empty()) doc.blocks.push_back(Block());
  return true;
}

}  // namespace

bool ReadDoc(const bytes& data, Doc& doc, std::wstring* err) {
  doc = Doc();
  DocReader r;
  return r.Read(data, doc, err);
}

}  // namespace qcsd
