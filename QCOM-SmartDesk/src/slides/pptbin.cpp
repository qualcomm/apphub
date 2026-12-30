// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// PowerPoint 97-2003 (.ppt) and .dps presentation import (MS-PPT): current user /
// user edit / persist directory chain, document atom (slide size), font collection, slide list
// text (title / body placeholders), OfficeArt drawings (text boxes, rectangles, ellipses,
// lines, pictures from the BLIP store and the "Pictures" stream, groups), character and
// paragraph runs (bold / italic / underline / size / colour / font / alignment / bullets)
// and speaker notes.
#include "slides.h"
#include "../common/cfb.h"
#include "../common/gfx.h"
#include <algorithm>
#include <cstring>
#include <functional>
#include <map>

namespace qcsd {
namespace sl {

namespace {

uint16_t R16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
uint32_t R32(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

struct RecH {
  uint16_t inst = 0, type = 0;
  uint8_t ver = 0;
  const uint8_t* d = nullptr;
  uint32_t len = 0;
};

bool ReadRec(const uint8_t* p, size_t n, RecH& r) {
  if (n < 8) return false;
  r.ver = p[0] & 0x0F;
  r.inst = R16(p) >> 4;
  r.type = R16(p + 2);
  r.len = R32(p + 4);
  if ((uint64_t)r.len + 8 > n) r.len = (uint32_t)(n - 8);
  r.d = p + 8;
  return true;
}

template <class F>
void ForChildren(const RecH& c, F f) {
  size_t pos = 0;
  while (pos + 8 <= c.len) {
    RecH r;
    if (!ReadRec(c.d + pos, c.len - pos, r)) break;
    f(r);
    pos += 8 + (size_t)r.len;
  }
}

bool FindChild(const RecH& c, uint16_t type, RecH& out) {
  bool found = false;
  ForChildren(c, [&](const RecH& r) { if (!found && r.type == type) { out = r; found = true; } });
  return found;
}

// Text of a TextCharsAtom / TextBytesAtom
std::wstring AtomText(const RecH& r) {
  std::wstring s;
  if (r.type == 0x0FA0) for (uint32_t i = 0; i + 1 < r.len; i += 2) s += (wchar_t)R16(r.d + i);
  else if (r.type == 0x0FA8) for (uint32_t i = 0; i < r.len; i++) s += (wchar_t)r.d[i];
  return s;
}

struct PfRun { uint32_t count; int level; bool bulletSet = false, bullet = false; int align = -1; };
struct CfRun { uint32_t count; int style = -1, styleMask = 0; int font = -1; int size = 0; int color = -1; int colorIdx = -1; };

void ParseStyleText(const RecH& r, size_t textLen, std::vector<PfRun>& pf, std::vector<CfRun>& cf) {
  size_t pos = 0, n = r.len;
  const uint8_t* p = r.d;
  size_t total = 0;
  auto need = [&](size_t k) { return pos + k <= n; };
  while (total < textLen + 1 && need(10)) {
    PfRun x;
    x.count = R32(p + pos);
    x.level = R16(p + pos + 4);
    uint32_t m = R32(p + pos + 6);
    pos += 10;
    if (m & 0x0F) { if (!need(2)) return; uint16_t fl = R16(p + pos); pos += 2; if (m & 1) { x.bulletSet = true; x.bullet = (fl & 1) != 0; } }
    if (m & (1u << 7)) pos += 2;   // bulletChar
    if (m & (1u << 4)) pos += 2;   // bulletFontRef
    if (m & (1u << 6)) pos += 2;   // bulletSize
    if (m & (1u << 5)) pos += 4;   // bulletColor
    if (m & (1u << 11)) { if (!need(2)) return; x.align = R16(p + pos); pos += 2; }
    if (m & (1u << 12)) pos += 2;  // lineSpacing
    if (m & (1u << 13)) pos += 2;  // spaceBefore
    if (m & (1u << 14)) pos += 2;  // spaceAfter
    if (m & (1u << 8)) pos += 2;   // leftMargin
    if (m & (1u << 10)) pos += 2;  // indent
    if (m & (1u << 15)) pos += 2;  // defaultTabSize
    if (m & (1u << 20)) { if (!need(2)) return; size_t c = R16(p + pos); pos += 2 + c * 4; }  // tabStops
    if (m & (1u << 16)) pos += 2;  // fontAlign
    if (m & ((1u << 17) | (1u << 18) | (1u << 19))) pos += 2;  // wrapFlags
    if (m & (1u << 21)) pos += 2;  // textDirection
    if (pos > n) return;
    pf.push_back(x);
    total += x.count;
    if (x.count == 0) break;
  }
  total = 0;
  while (total < textLen + 1 && need(8)) {
    CfRun x;
    x.count = R32(p + pos);
    uint32_t m = R32(p + pos + 4);
    pos += 8;
    if (m & 0xFFFF) { if (!need(2)) return; x.style = R16(p + pos); x.styleMask = m & 0xFFFF; pos += 2; }
    if (m & (1u << 16)) { if (!need(2)) return; x.font = R16(p + pos); pos += 2; }
    if (m & (1u << 21)) pos += 2;
    if (m & (1u << 22)) pos += 2;
    if (m & (1u << 23)) pos += 2;
    if (m & (1u << 17)) { if (!need(2)) return; x.size = (int16_t)R16(p + pos); pos += 2; }
    if (m & (1u << 18)) {
      if (!need(4)) return;
      const uint8_t* c = p + pos;
      if (c[3] == 0xFE) x.color = (int)RGB(c[0], c[1], c[2]);
      else x.colorIdx = c[3];
      pos += 4;
    }
    if (m & (1u << 19)) pos += 2;
    if (m & (1u << 20)) pos += 4;
    if (m & (1u << 24)) pos += 2;
    if (m & (1u << 25)) pos += 2;
    if (m & (1u << 26)) pos += 4;
    if (pos > n) return;
    cf.push_back(x);
    total += x.count;
    if (x.count == 0) break;
  }
}

struct TextBlock {
  int textType = -1;
  std::wstring text;
  std::vector<PfRun> pf;
  std::vector<CfRun> cf;
};

class PptReader {
 public:
  bool Read(const bytes& data, Deck& deck, std::wstring* err);

 private:
  bool Fail(std::wstring* err, const wchar_t* en, const wchar_t* zh) { if (err) *err = tr(en, zh); return false; }
  bool Persist(uint32_t id, RecH& r) const {
    auto it = persist_.find(id);
    if (it == persist_.end() || it->second + 8 > doc_.size()) return false;
    return ReadRec(&doc_[it->second], doc_.size() - it->second, r);
  }
  void Paras(const TextBlock& tb, Shape& sh);
  void Drawing(const RecH& ppDrawing, Slide& s, const std::vector<TextBlock>& slideTexts, bool notes, std::wstring* notesText);
  void ShapeRec(const RecH& sp, Slide& s, const std::vector<TextBlock>& slideTexts, bool notes, std::wstring* notesText,
                const std::function<void(double&, double&, double&, double&)>& xf);
  bool Blip(int pib, bytes& img, std::string& ext);

  bytes doc_, pics_;
  std::map<uint32_t, uint32_t> persist_;
  std::vector<std::wstring> fonts_;
  std::vector<RecH> bstore_;
  COLORREF scheme_[8] = {RGB(255, 255, 255), RGB(0, 0, 0), RGB(128, 128, 128), RGB(0, 0, 0), RGB(0xBB, 0xE0, 0xE3), RGB(0x33, 0x33, 0x99), RGB(0, 0x99, 0x99), RGB(0x99, 0xCC, 0)};
  Deck* deck_ = nullptr;
};

bool TextFromClientTextbox(const RecH& tbx, TextBlock& tb) {
  bool any = false;
  ForChildren(tbx, [&](const RecH& r) {
    if (r.type == 0x0F9F && r.len >= 4) tb.textType = (int)R32(r.d);
    else if (r.type == 0x0FA0 || r.type == 0x0FA8) { tb.text = AtomText(r); any = true; }
    else if (r.type == 0x0FA1) ParseStyleText(r, tb.text.size(), tb.pf, tb.cf);
  });
  return any;
}

void PptReader::Paras(const TextBlock& tb, Shape& sh) {
  sh.paras.clear();
  std::wstring t = tb.text;
  size_t pfi = 0, cfi = 0;
  uint32_t pfLeft = tb.pf.empty() ? 0xFFFFFFFF : tb.pf[0].count, cfLeft = tb.cf.empty() ? 0xFFFFFFFF : tb.cf[0].count;
  TextPara para;
  bool paraInit = false;
  auto initPara = [&]() {
    if (paraInit) return;
    paraInit = true;
    para = TextPara();
    para.align = (sh.phType == 3 || sh.phType == 4) ? 1 : 0;
    para.bullet = sh.phType == 2;
    if (pfi < tb.pf.size()) {
      const PfRun& p = tb.pf[pfi];
      para.level = std::min(p.level, 4);
      if (p.bulletSet) para.bullet = p.bullet;
      if (p.align >= 0) para.align = p.align == 1 ? 1 : p.align == 2 ? 2 : p.align == 3 ? 3 : 0;
    }
  };
  auto curRun = [&]() {
    TextRun r;
    if (cfi < tb.cf.size()) {
      const CfRun& c = tb.cf[cfi];
      if (c.style >= 0) {
        if (c.styleMask & 1) r.b = (c.style & 1) != 0;
        if (c.styleMask & 2) r.i = (c.style & 2) != 0;
        if (c.styleMask & 4) r.u = (c.style & 4) != 0;
      }
      if (c.size > 0) r.size = c.size * 100;
      if (c.color != -1) r.color = c.color;
      else if (c.colorIdx >= 0 && c.colorIdx < 8 && c.colorIdx != 1 && c.colorIdx != 3) r.color = (int)scheme_[c.colorIdx];
      if (c.font >= 0 && c.font < (int)fonts_.size()) r.font = fonts_[c.font];
    }
    return r;
  };
  for (size_t i = 0; i <= t.size(); i++) {
    initPara();
    wchar_t ch = i < t.size() ? t[i] : L'\r';
    if (ch == L'\r') {
      if (para.runs.empty()) para.runs.push_back(curRun());
      sh.paras.push_back(para);
      paraInit = false;
    } else {
      wchar_t c = ch == 0x0B ? L'\v' : ch;
      TextRun r = curRun();
      if (!para.runs.empty()) {
        TextRun& b = para.runs.back();
        if (b.b == r.b && b.i == r.i && b.u == r.u && b.size == r.size && b.color == r.color && b.font == r.font) { b.text += c; r.text.clear(); }
        else { r.text = c; para.runs.push_back(r); }
      } else { r.text = c; para.runs.push_back(r); }
    }
    if (pfLeft != 0xFFFFFFFF && --pfLeft == 0 && pfi + 1 < tb.pf.size()) pfLeft = tb.pf[++pfi].count;
    if (cfLeft != 0xFFFFFFFF && --cfLeft == 0 && cfi + 1 < tb.cf.size()) cfLeft = tb.cf[++cfi].count;
  }
  // drop the empty paragraph produced by a trailing CR
  if (sh.paras.size() > 1 && !t.empty() && t.back() == L'\r' && sh.paras.back().PlainText().empty()) sh.paras.pop_back();
  // runs without an explicit size use the shape default
  for (auto& p : sh.paras)
    for (auto& r : p.runs)
      if (r.size == sh.defSize) r.size = 0;
}

bool PptReader::Blip(int pib, bytes& img, std::string& ext) {
  if (pib < 1 || pib > (int)bstore_.size()) return false;
  const RecH& fbse = bstore_[pib - 1];
  if (fbse.len < 36) return false;
  uint32_t size = R32(fbse.d + 20), foDelay = R32(fbse.d + 28);
  size_t cbName = fbse.d[33];
  bool ok = false;
  if (fbse.len >= 36 + cbName + 8) ok = ParseOfficeArtBlip(fbse.d + 36 + cbName, fbse.len - 36 - cbName, img, ext);
  if (!ok && size && foDelay != 0xFFFFFFFF && (uint64_t)foDelay + 8 <= pics_.size())
    ok = ParseOfficeArtBlip(&pics_[foDelay], pics_.size() - foDelay, img, ext);
  if (ok && ext == "bmp") {
    auto bmp = LoadImageBytes(img);
    bytes png;
    if (!bmp || !EncodeImage(bmp.get(), L"image/png", png)) return false;
    img = std::move(png);
    ext = "png";
  }
  return ok;
}

void PptReader::ShapeRec(const RecH& sp, Slide& s, const std::vector<TextBlock>& slideTexts, bool notes, std::wstring* notesText,
                         const std::function<void(double&, double&, double&, double&)>& xf) {
  if (sp.type == 0xF003) {  // group: first child is the group shape itself (FSPGR + anchor)
    double gx = 0, gy = 0, gw = 0, gh = 0;  // child coordinate space
    double ax = 0, ay = 0, aw = 0, ah = 0;  // group rectangle in parent coordinates
    bool first = true, haveG = false, haveA = false;
    std::vector<RecH> kids;
    ForChildren(sp, [&](const RecH& r) {
      if (first && r.type == 0xF004) {
        first = false;
        ForChildren(r, [&](const RecH& q) {
          if (q.type == 0xF009 && q.len >= 16) { gx = (int32_t)R32(q.d); gy = (int32_t)R32(q.d + 4); gw = (int32_t)R32(q.d + 8) - gx; gh = (int32_t)R32(q.d + 12) - gy; haveG = true; }
          if (q.type == 0xF010 && q.len >= 8) {
            if (q.len >= 16) { ay = (int32_t)R32(q.d); ax = (int32_t)R32(q.d + 4); aw = (int32_t)R32(q.d + 8) - ax; ah = (int32_t)R32(q.d + 12) - ay; }
            else { ay = (int16_t)R16(q.d); ax = (int16_t)R16(q.d + 2); aw = (int16_t)R16(q.d + 4) - ax; ah = (int16_t)R16(q.d + 6) - ay; }
            haveA = true;
          }
          if (q.type == 0xF00F && q.len >= 16) { ax = (int32_t)R32(q.d); ay = (int32_t)R32(q.d + 4); aw = (int32_t)R32(q.d + 8) - ax; ah = (int32_t)R32(q.d + 12) - ay; haveA = true; }
        });
        return;
      }
      first = false;
      kids.push_back(r);
    });
    auto child = [=](double& x, double& y, double& w, double& h) {
      if (haveG && haveA && gw != 0 && gh != 0) {
        double sx = aw / gw, sy = ah / gh;
        x = ax + (x - gx) * sx;
        y = ay + (y - gy) * sy;
        w *= sx;
        h *= sy;
      }
      xf(x, y, w, h);
    };
    for (auto& k : kids) ShapeRec(k, s, slideTexts, notes, notesText, child);
    return;
  }
  if (sp.type != 0xF004) return;
  int shapeType = -1;
  uint32_t spFlags = 0;
  double x = 0, y = 0, w = 0, h = 0;
  bool anchored = false;
  int ph = -1;
  TextBlock tb;
  bool hasText = false;
  int outlineRef = -1;
  int fill = -2, line = -2, lineW = 9525, pib = -1;
  bool filled = true, lined = true, fillSet = false, lineSet = false;
  bool flipH = false, flipV = false;
  int rot = 0;
  ForChildren(sp, [&](const RecH& r) {
    switch (r.type) {
      case 0xF00A: if (r.len >= 8) { shapeType = r.inst; spFlags = R32(r.d + 4); } break;
      case 0xF00B: case 0xF121: {  // OfficeArtFOPT / tertiary
        size_t cnt = r.inst;
        for (size_t k = 0; k < cnt && (k + 1) * 6 <= r.len; k++) {
          uint16_t id = R16(r.d + k * 6) & 0x3FFF;
          uint32_t v = R32(r.d + k * 6 + 2);
          auto color = [&](uint32_t c) -> int {
            if (c & 0x08000000) return (c & 0xFF) < 8 ? (int)scheme_[c & 0xFF] : -1;  // scheme index
            return (int)(c & 0xFFFFFF);  // COLORREF order (r, g, b)
          };
          switch (id) {
            case 0x0004: rot = (int)((int32_t)v / 65536.0 * 60000); break;
            case 0x0104: pib = (int)v; break;
            case 0x0181: fill = color(v); break;
            case 0x01BF: if (v & (1u << 20)) { filled = (v & (1u << 4)) != 0; fillSet = true; } break;
            case 0x01C0: line = color(v); break;
            case 0x01CB: lineW = (int)v; break;
            case 0x01FF: if (v & (1u << 19)) { lined = (v & (1u << 3)) != 0; lineSet = true; } break;
          }
        }
        break;
      }
      case 0xF010:
        if (r.len >= 16) { y = (int32_t)R32(r.d); x = (int32_t)R32(r.d + 4); w = (int32_t)R32(r.d + 8) - x; h = (int32_t)R32(r.d + 12) - y; anchored = true; }
        else if (r.len >= 8) { y = (int16_t)R16(r.d); x = (int16_t)R16(r.d + 2); w = (int16_t)R16(r.d + 4) - x; h = (int16_t)R16(r.d + 6) - y; anchored = true; }
        break;
      case 0xF00F:
        if (r.len >= 16) { x = (int32_t)R32(r.d); y = (int32_t)R32(r.d + 4); w = (int32_t)R32(r.d + 8) - x; h = (int32_t)R32(r.d + 12) - y; anchored = true; }
        break;
      case 0xF011:  // client data: placeholder
        ForChildren(r, [&](const RecH& q) { if (q.type == 0x0BC3 && q.len >= 5) ph = q.d[4]; });
        break;
      case 0xF00D:  // client textbox
        ForChildren(r, [&](const RecH& q) { if (q.type == 0x0F9E && q.len >= 4) outlineRef = (int)R32(q.d); });
        hasText = TextFromClientTextbox(r, tb);
        break;
    }
  });
  if (spFlags & 0x01) return;  // fGroup handled above; patriarch / deleted shapes
  if (spFlags & (0x04 | 0x08 | 0x400)) return;  // patriarch / deleted / background
  flipH = (spFlags & 0x40) != 0;
  flipV = (spFlags & 0x80) != 0;
  if (outlineRef >= 0 && outlineRef < (int)slideTexts.size() && !hasText) { tb = slideTexts[outlineRef]; hasText = true; }
  if (notes) {
    if (ph == 0x0B || ph == 0x05) return;  // slide image on the notes page
    if (ph != 0x0C && tb.textType != 2) return;  // header / footer / slide number fields
    if (hasText && notesText) {
      if (!notesText->empty()) *notesText += L"\n";
      std::wstring t = tb.text;
      for (auto& c : t) if (c == L'\r' || c == 0x0B) c = L'\n';
      *notesText += t;
    }
    return;
  }
  if (ph == 0x07 || ph == 0x08 || ph == 0x09 || ph == 0x0A) return;  // date / number / footer / header placeholders
  if (!anchored) {  // placeholder positioned by the master: use the default layout boxes
    bool centre = ph == 0x0F || ph == 0x10 || ph == 0x03 || ph == 0x04;
    bool title = ph == 0x0D || ph == 0x0F || ph == 0x01 || ph == 0x03;
    if (ph <= 0) return;
    Slide t = MakeSlide(*deck_, centre ? 0 : 1);
    if (t.shapes.size() < 2) return;
    const Shape& b = t.shapes[title ? 0 : 1];
    const double toMaster = 576.0 / 914400.0;
    x = b.x * toMaster; y = b.y * toMaster; w = b.cx * toMaster; h = b.cy * toMaster;
  }
  xf(x, y, w, h);
  const double emu = 914400.0 / 576.0;
  Shape sh;
  sh.x = (long long)(x * emu);
  sh.y = (long long)(y * emu);
  sh.cx = (long long)(std::max(0.0, w) * emu);
  sh.cy = (long long)(std::max(0.0, h) * emu);
  sh.flipH = flipH;
  sh.flipV = flipV;
  sh.rot = rot;
  switch (ph) {
    case 0x0D: case 0x01: case 0x11: sh.phType = 1; break;
    case 0x0E: case 0x02: case 0x13: case 0x12: case 0x19: sh.phType = 2; break;
    case 0x0F: case 0x03: sh.phType = 3; break;
    case 0x10: case 0x04: sh.phType = 4; break;
    default: sh.phType = 0;
  }
  if (sh.phType == 0 && hasText && (tb.textType == 0 || tb.textType == 6)) sh.phType = tb.textType == 6 ? 3 : 1;
  sh.defSize = sh.phType == 1 ? 4400 : sh.phType == 3 ? 5400 : sh.phType == 2 ? 2800 : sh.phType == 4 ? 2400 : 1800;
  sh.anchor = sh.phType == 1 ? 1 : sh.phType == 3 ? 2 : 0;
  if (sh.phType == 1 || sh.phType == 3) sh.name = L"Title";
  // geometry
  switch (shapeType) {
    case 1: sh.kind = Kind::Rect; break;
    case 2: sh.kind = Kind::RoundRect; break;
    case 3: sh.kind = Kind::Ellipse; break;
    case 5: sh.kind = Kind::Triangle; break;
    case 13: sh.kind = Kind::Arrow; break;
    case 20: case 32: sh.kind = Kind::Line; break;
    case 75: sh.kind = Kind::Picture; break;
    default: sh.kind = Kind::Text;
  }
  if (ph > 0 && sh.kind == Kind::Rect) sh.kind = Kind::Text;  // placeholders are rectangles without own geometry
  if (pib > 0 && (shapeType == 75 || sh.kind != Kind::Line)) {
    bytes img;
    std::string ext;
    if (Blip(pib, img, ext)) { sh.kind = Kind::Picture; sh.image = std::move(img); sh.imageExt = ext; }
    else if (shapeType == 75) return;
  }
  if (sh.kind == Kind::Picture && sh.image.empty()) return;
  if (sh.kind != Kind::Text && sh.kind != Kind::Picture) {
    sh.fill = (fillSet && !filled) ? -1 : (fill == -2 ? (int)RGB(0x44, 0x72, 0xC4) : fill);
    sh.line = (lineSet && !lined) ? -1 : (line == -2 ? (int)RGB(0x2F, 0x52, 0x8F) : line);
    if (sh.kind == Kind::Line) { sh.fill = -1; if (sh.line == -1) sh.line = 0; }
    sh.lineW = lineW;
    sh.defColor = (int)RGB(255, 255, 255);
    sh.anchor = 1;
  } else if (sh.kind == Kind::Text) {
    if (fillSet && filled && fill >= 0) sh.fill = fill;
    if (lineSet && lined && line >= 0) { sh.line = line; sh.lineW = lineW; }
  }
  if (hasText) Paras(tb, sh);
  else if (sh.kind == Kind::Text) {
    if (sh.phType == 0) return;  // empty text box
    DefaultText(*deck_, sh);
  }
  if (sh.kind != Kind::Text && sh.kind != Kind::Picture && !hasText) sh.paras.clear();
  for (auto& p : sh.paras)
    if (sh.kind != Kind::Text) p.align = p.align == 0 && !hasText ? 1 : p.align;
  s.shapes.push_back(std::move(sh));
}

void PptReader::Drawing(const RecH& ppDrawing, Slide& s, const std::vector<TextBlock>& slideTexts, bool notes, std::wstring* notesText) {
  RecH dg;
  if (!FindChild(ppDrawing, 0xF002, dg)) return;
  RecH spgr;
  if (!FindChild(dg, 0xF003, spgr)) return;
  auto ident = [](double&, double&, double&, double&) {};
  // the top level group's first shape is the patriarch: skip it, walk the others directly
  bool first = true;
  ForChildren(spgr, [&](const RecH& r) {
    if (first) { first = false; if (r.type == 0xF004) return; }
    ShapeRec(r, s, slideTexts, notes, notesText, ident);
  });
  // background shape (fill colour of the slide)
  RecH bg;
  if (!notes && FindChild(dg, 0xF004, bg)) {
    int fill = -2;
    bool filled = true;
    ForChildren(bg, [&](const RecH& r) {
      if (r.type != 0xF00B) return;
      for (size_t k = 0; k < r.inst && (k + 1) * 6 <= r.len; k++) {
        uint16_t id = R16(r.d + k * 6) & 0x3FFF;
        uint32_t v = R32(r.d + k * 6 + 2);
        if (id == 0x0181) fill = (v & 0x08000000) ? ((v & 0xFF) < 8 ? (int)scheme_[v & 0xFF] : -2) : (int)(v & 0xFFFFFF);
        if (id == 0x01BF && (v & (1u << 20))) filled = (v & (1u << 4)) != 0;
      }
    });
    if (fill >= 0 && filled && fill != (int)RGB(255, 255, 255)) s.bg = fill;
  }
}

bool PptReader::Read(const bytes& data, Deck& deck, std::wstring* err) {
  deck_ = &deck;
  CfbReader cfb;
  if (!cfb.Open(data)) return Fail(err, L"The file is not a valid PowerPoint 97-2003 presentation (damaged OLE container).", L"文件不是有效的 PowerPoint 97-2003 演示文稿（OLE 容器已损坏）。");
  bytes cu;
  if (!cfb.Read(L"PowerPoint Document", doc_)) return Fail(err, L"The file does not contain a PowerPoint document stream.", L"文件中没有 PowerPoint 文档数据流。");
  if (cfb.Has(L"EncryptedSummary")) return Fail(err, L"This presentation is password-protected (encrypted) and cannot be opened.", L"此演示文稿受密码保护（已加密），无法打开。");
  cfb.Read(L"Pictures", pics_);
  uint32_t offEdit = 0xFFFFFFFF;
  if (cfb.Read(L"Current User", cu) && cu.size() >= 20) {
    if (R32(&cu[12]) == 0xF3D1C4DF) return Fail(err, L"This presentation is password-protected (encrypted) and cannot be opened.", L"此演示文稿受密码保护（已加密），无法打开。");
    offEdit = R32(&cu[16]);
  }
  // find the last UserEditAtom: from Current User, or by scanning
  auto isEdit = [&](uint32_t off) { return (uint64_t)off + 8 + 28 <= doc_.size() && R16(&doc_[off + 2]) == 0x0FF5; };
  if (!isEdit(offEdit)) {
    offEdit = 0xFFFFFFFF;
    size_t pos = 0;
    while (pos + 8 <= doc_.size()) {
      uint32_t len = R32(&doc_[pos + 4]);
      if (R16(&doc_[pos + 2]) == 0x0FF5) offEdit = (uint32_t)pos;
      if ((uint64_t)pos + 8 + len > doc_.size()) break;
      pos += 8 + len;
    }
    if (offEdit == 0xFFFFFFFF) return Fail(err, L"The presentation structure is damaged.", L"演示文稿结构已损坏。");
  }
  uint32_t docRef = R32(&doc_[offEdit + 8 + 16]);
  // persist directory chain (newest first: keep first value seen)
  uint32_t cur = offEdit;
  for (int guard = 0; guard < 4096 && isEdit(cur); guard++) {
    const uint8_t* ue = &doc_[cur + 8];
    uint32_t last = R32(ue + 8), dirOff = R32(ue + 12);
    if ((uint64_t)dirOff + 8 <= doc_.size() && R16(&doc_[dirOff + 2]) == 0x1772) {
      uint32_t len = R32(&doc_[dirOff + 4]);
      size_t p = dirOff + 8, end = std::min<size_t>(doc_.size(), (size_t)dirOff + 8 + len);
      while (p + 4 <= end) {
        uint32_t v = R32(&doc_[p]);
        uint32_t id = v & 0xFFFFF, cnt = v >> 20;
        p += 4;
        for (uint32_t k = 0; k < cnt && p + 4 <= end; k++, p += 4)
          if (!persist_.count(id + k)) persist_[id + k] = R32(&doc_[p]);
      }
    }
    if (last == 0 || last == cur) break;
    cur = last;
  }
  RecH docRec;
  if (!Persist(docRef, docRec) || docRec.type != 0x03E8) return Fail(err, L"The presentation structure is damaged.", L"演示文稿结构已损坏。");
  // document atom, fonts, picture store, slide lists
  struct SlideRef { uint32_t persist = 0, slideId = 0; std::vector<TextBlock> texts; };
  std::vector<SlideRef> slides, notesRefs;
  ForChildren(docRec, [&](const RecH& r) {
    if (r.type == 0x03E9 && r.len >= 8) {
      int32_t w = (int32_t)R32(r.d), h = (int32_t)R32(r.d + 4);
      if (w > 0 && h > 0) { deck.cx = (long long)(w * 1587.5); deck.cy = (long long)(h * 1587.5); }
    } else if (r.type == 0x03F2) {  // Environment
      RecH fc;
      if (FindChild(r, 0x07D5, fc))
        ForChildren(fc, [&](const RecH& f) {
          if (f.type != 0x0FB7) return;
          std::wstring n;
          for (uint32_t i = 0; i + 1 < std::min<uint32_t>(64, f.len); i += 2) { wchar_t c = (wchar_t)R16(f.d + i); if (!c) break; n += c; }
          fonts_.push_back(n);
        });
    } else if (r.type == 0x040B) {  // PPDrawingGroup -> DggContainer -> BStore
      RecH dgg, bs;
      if (FindChild(r, 0xF000, dgg) && FindChild(dgg, 0xF001, bs)) ForChildren(bs, [&](const RecH& f) { if (f.type == 0xF007) bstore_.push_back(f); });
    } else if (r.type == 0x0FF0) {  // SlideListWithText
      std::vector<SlideRef>* list = r.inst == 0 ? &slides : r.inst == 2 ? &notesRefs : nullptr;
      if (!list) return;
      ForChildren(r, [&](const RecH& a) {
        if (a.type == 0x03F3 && a.len >= 16) {
          SlideRef s;
          s.persist = R32(a.d);
          s.slideId = R32(a.d + 12);
          list->push_back(s);
        } else if (!list->empty()) {
          auto& texts = list->back().texts;
          if (a.type == 0x0F9F && a.len >= 4) { TextBlock tb; tb.textType = (int)R32(a.d); texts.push_back(tb); }
          else if ((a.type == 0x0FA0 || a.type == 0x0FA8) && !texts.empty()) texts.back().text = AtomText(a);
          else if (a.type == 0x0FA1 && !texts.empty()) ParseStyleText(a, texts.back().text.size(), texts.back().pf, texts.back().cf);
        }
      });
    }
  });
  std::map<uint32_t, uint32_t> notesById;
  for (auto& n : notesRefs) notesById[n.slideId] = n.persist;
  deck.slides.clear();
  for (auto& ref : slides) {
    RecH sr;
    if (!Persist(ref.persist, sr) || sr.type != 0x03EE) continue;
    Slide s;
    uint32_t notesId = 0;
    ForChildren(sr, [&](const RecH& r) {
      if (r.type == 0x03EF && r.len >= 24) notesId = R32(r.d + 16);
      if (r.type == 0x07F0 && r.len >= 32) for (int k = 0; k < 8; k++) scheme_[k] = RGB(r.d[k * 4], r.d[k * 4 + 1], r.d[k * 4 + 2]);
    });
    ForChildren(sr, [&](const RecH& r) { if (r.type == 0x040C) Drawing(r, s, ref.texts, false, nullptr); });
    // placeholder texts that have no shape in the drawing (older files): add title/body boxes
    if (s.shapes.empty() && !ref.texts.empty()) {
      Slide tmpl = MakeSlide(deck, 1);
      for (auto& tb : ref.texts) {
        int want = (tb.textType == 0 || tb.textType == 6) ? 1 : 2;
        for (auto& shp : tmpl.shapes)
          if (shp.phType == want) { Shape c = shp; Paras(tb, c); s.shapes.push_back(c); break; }
      }
    }
    if (notesId) {
      auto it = notesById.find(notesId);
      RecH nr;
      if (it != notesById.end() && Persist(it->second, nr) && nr.type == 0x03F0) {
        std::wstring nt;
        ForChildren(nr, [&](const RecH& r) { if (r.type == 0x040C) { Slide dummy; Drawing(r, dummy, {}, true, &nt); } });
        s.notes = nt;
      }
    }
    deck.slides.push_back(std::move(s));
  }
  if (deck.slides.empty()) deck.slides.push_back(MakeSlide(deck, 2));
  return true;
}

}  // namespace

bool ReadPpt(const bytes& data, Deck& deck, std::wstring* err) {
  deck = Deck();
  PptReader r;
  return r.Read(data, deck, err);
}

}  // namespace sl
}  // namespace qcsd
