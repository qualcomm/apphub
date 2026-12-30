// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// Excel 97-2003 (.xls, BIFF8) and .et workbook import: OLE2 "Workbook" stream,
// shared strings, cells (LABELSST / LABEL / NUMBER / RK / MULRK / BOOLERR / FORMULA with
// cached results), formulas decompiled from their parsed token form, fonts, XF formats,
// number formats, palette, column widths, row heights, merged cells and frozen panes.
#include "sheet.h"
#include "../common/cfb.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cwctype>
#include <functional>

namespace qcsd {

std::wstring BiffFormulaToText(const uint8_t* p, size_t n, int baseR, int baseC, const std::vector<std::wstring>& sheetOfXti,
                               const std::vector<std::wstring>& names, const std::vector<std::wstring>& externNames, bool* ok);

namespace {

uint16_t R16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
uint32_t R32(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
double RDbl(const uint8_t* p) { double d; memcpy(&d, p, 8); return d; }

double RkToDouble(uint32_t rk) {
  double d;
  if (rk & 2) d = (double)((int32_t)rk >> 2);
  else {
    uint64_t bits = (uint64_t)(rk & 0xFFFFFFFC) << 32;
    memcpy(&d, &bits, 8);
  }
  if (rk & 1) d /= 100;
  return d;
}

const uint32_t kDefPalette[56] = {
    0x000000, 0xFFFFFF, 0xFF0000, 0x00FF00, 0x0000FF, 0xFFFF00, 0xFF00FF, 0x00FFFF, 0x800000, 0x008000, 0x000080, 0x808000, 0x800080, 0x008080,
    0xC0C0C0, 0x808080, 0x9999FF, 0x993366, 0xFFFFCC, 0xCCFFFF, 0x660066, 0xFF8080, 0x0066CC, 0xCCCCFF, 0x000080, 0xFF00FF, 0xFFFF00, 0x00FFFF,
    0x800080, 0x800000, 0x008080, 0x0000FF, 0x00CCFF, 0xCCFFFF, 0xCCFFCC, 0xFFFF99, 0x99CCFF, 0xFF99CC, 0xCC99FF, 0xFFCC99, 0x3366FF, 0x33CCCC,
    0x99CC00, 0xFFCC00, 0xFF9900, 0xFF6600, 0x666699, 0x969696, 0x003366, 0x339966, 0x003300, 0x333300, 0x993300, 0x993366, 0x333399, 0x333333};

std::wstring BuiltinFmt(int id) {
  switch (id) {
    case 0: return L"General";
    case 1: return L"0";
    case 2: return L"0.00";
    case 3: return L"#,##0";
    case 4: return L"#,##0.00";
    case 5: return L"\"$\"#,##0_);(\"$\"#,##0)";
    case 6: return L"\"$\"#,##0_);[Red](\"$\"#,##0)";
    case 7: return L"\"$\"#,##0.00_);(\"$\"#,##0.00)";
    case 8: return L"\"$\"#,##0.00_);[Red](\"$\"#,##0.00)";
    case 9: return L"0%";
    case 10: return L"0.00%";
    case 11: return L"0.00E+00";
    case 12: return L"# ?/?";
    case 13: return L"# ??/??";
    case 14: return L"yyyy/m/d";
    case 15: return L"d-mmm-yy";
    case 16: return L"d-mmm";
    case 17: return L"mmm-yy";
    case 18: return L"h:mm AM/PM";
    case 19: return L"h:mm:ss AM/PM";
    case 20: return L"h:mm";
    case 21: return L"h:mm:ss";
    case 22: return L"yyyy/m/d h:mm";
    case 37: return L"#,##0 ;(#,##0)";
    case 38: return L"#,##0 ;[Red](#,##0)";
    case 39: return L"#,##0.00;(#,##0.00)";
    case 40: return L"#,##0.00;[Red](#,##0.00)";
    case 45: return L"mm:ss";
    case 46: return L"[h]:mm:ss";
    case 47: return L"mm:ss.0";
    case 48: return L"##0.0E+0";
    case 49: return L"@";
    case 56: return L"yyyy\"年\"m\"月\"d\"日\"";
    case 57: case 58: return L"yyyy\"年\"m\"月\"";
    default: return L"General";
  }
}

bool IsDateFmt(const std::wstring& f) {
  bool q = false;
  for (size_t i = 0; i < f.size(); i++) {
    wchar_t c = f[i];
    if (c == L'"') { q = !q; continue; }
    if (q) continue;
    if (c == L'[') { while (i < f.size() && f[i] != L']') i++; continue; }
    if (c == L'\\') { i++; continue; }
    wchar_t l = (wchar_t)towlower(c);
    if (l == L'y' || l == L'd' || l == L'm' || l == L'h' || l == L's') return true;
  }
  return false;
}

// Record stream with CONTINUE-aware string reading.
struct Rec {
  uint16_t type;
  std::vector<uint8_t> d;          // record data with following CONTINUE records appended
  std::vector<size_t> bounds;      // offsets where a CONTINUE record starts
};

struct Cursor {
  const Rec& r;
  size_t pos = 0;
  explicit Cursor(const Rec& rec) : r(rec) {}
  bool Left(size_t n) const { return pos + n <= r.d.size(); }
  uint8_t U8() { return pos < r.d.size() ? r.d[pos++] : 0; }
  uint16_t U16() { uint16_t v = Left(2) ? R16(&r.d[pos]) : 0; pos += 2; return v; }
  uint32_t U32() { uint32_t v = Left(4) ? R32(&r.d[pos]) : 0; pos += 4; return v; }
  bool AtBound() const { return std::binary_search(r.bounds.begin(), r.bounds.end(), pos); }
  // XLUnicodeRichExtendedString / XLUnicodeString body; cch already read.
  std::wstring Chars(size_t cch, bool high) {
    std::wstring s;
    s.reserve(cch);
    while (s.size() < cch && pos < r.d.size()) {
      if (!s.empty() && AtBound()) high = (U8() & 1) != 0;  // continued character data starts with a flags byte
      if (high) { if (!Left(2)) break; s += (wchar_t)R16(&r.d[pos]); pos += 2; }
      else s += (wchar_t)r.d[pos++];
    }
    return s;
  }
  std::wstring XLString(bool cch16) {
    size_t cch = cch16 ? U16() : U8();
    uint8_t fl = U8();
    size_t runs = 0, ext = 0;
    if (fl & 8) runs = U16();
    if (fl & 4) ext = U32();
    std::wstring s = Chars(cch, (fl & 1) != 0);
    pos += runs * 4 + ext;
    return s;
  }
};

struct Font { bool b = false, i = false, u = false, s = false; int color = -1, size = 11; std::wstring name; };

class XlsReader {
 public:
  explicit XlsReader(const std::vector<uint8_t>& s) : st_(s) {}

  bool Next(Rec& r) {
    if (pos_ + 4 > st_.size()) return false;
    r.type = R16(&st_[pos_]);
    size_t len = R16(&st_[pos_ + 2]);
    recStart_ = pos_;
    pos_ += 4;
    if (pos_ + len > st_.size()) len = st_.size() - pos_;
    r.d.assign(st_.begin() + pos_, st_.begin() + pos_ + len);
    r.bounds.clear();
    pos_ += len;
    // merge CONTINUE records for records that may span them
    if (r.type == 0xFC || r.type == 0x207 || r.type == 0x204 || r.type == 0x0018 || r.type == 0x23 || r.type == 0x41E || r.type == 0x06 || r.type == 0x4BC || r.type == 0x221) {
      while (pos_ + 4 <= st_.size() && R16(&st_[pos_]) == 0x3C) {
        size_t cl = R16(&st_[pos_ + 2]);
        pos_ += 4;
        if (pos_ + cl > st_.size()) cl = st_.size() - pos_;
        r.bounds.push_back(r.d.size());
        r.d.insert(r.d.end(), st_.begin() + pos_, st_.begin() + pos_ + cl);
        pos_ += cl;
      }
    }
    return true;
  }
  void Seek(size_t p) { pos_ = p; }
  size_t Pos() const { return pos_; }

 private:
  const std::vector<uint8_t>& st_;
  size_t pos_ = 0, recStart_ = 0;
};

int PaletteColor(const std::vector<uint32_t>& pal, int icv) {
  uint32_t rgb;
  if (icv >= 0 && icv < 8) rgb = kDefPalette[icv];
  else if (icv >= 8 && icv < 8 + (int)pal.size()) rgb = pal[icv - 8];
  else if (pal.empty() && icv >= 8 && icv < 64) rgb = kDefPalette[icv - 8];
  else return -1;  // system / automatic colours
  return (int)RGB((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
}

std::wstring NumInput(double d) {
  wchar_t buf[64];
  swprintf(buf, 64, L"%.15g", d);
  return buf;
}

void SetLiteralInput(Cell& cell) {
  switch (cell.v.t) {
    case Value::Num: cell.input = NumInput(cell.v.n); break;
    case Value::Str: {
      double d;
      std::wstring h;
      cell.input = ParseNumber(cell.v.s, d, &h) || (!cell.v.s.empty() && (cell.v.s[0] == L'=' || cell.v.s[0] == L'\'')) ? L"'" + cell.v.s : cell.v.s;
      break;
    }
    case Value::Bool: cell.input = cell.v.n ? L"TRUE" : L"FALSE"; break;
    case Value::Err: cell.input = cell.v.s; break;
    default: break;
  }
}

const wchar_t* ErrText(int e) {
  switch (e) {
    case 0x00: return L"#NULL!";
    case 0x07: return L"#DIV/0!";
    case 0x0F: return L"#VALUE!";
    case 0x17: return L"#REF!";
    case 0x1D: return L"#NAME?";
    case 0x24: return L"#NUM!";
    case 0x2A: return L"#N/A";
    default: return L"#N/A";
  }
}

}  // namespace

bool ReadXls(const bytes& data, Workbook& wb, std::wstring* err) {
  wb = Workbook();
  CfbReader cfb;
  auto fail = [&](const wchar_t* en, const wchar_t* zh) { if (err) *err = tr(en, zh); return false; };
  if (!cfb.Open(data)) return fail(L"The file is not a valid Excel 97-2003 workbook (damaged OLE container).", L"文件不是有效的 Excel 97-2003 工作簿（OLE 容器已损坏）。");
  bytes st;
  if (!cfb.Read(L"Workbook", st) && !cfb.Read(L"Book", st))
    return fail(L"The file does not contain an Excel workbook stream.", L"文件中没有 Excel 工作簿数据流。");
  if (st.size() < 8 || R16(&st[0]) != 0x809) return fail(L"The workbook stream is damaged.", L"工作簿数据流已损坏。");
  if (R16(&st[4]) != 0x600)
    return fail(L"This workbook uses the Excel 5.0/95 format, which is not supported. Open it in a spreadsheet application and save it as .xlsx or .xls (97-2003).",
                L"此工作簿是 Excel 5.0/95 格式，不受支持。请在表格软件中另存为 .xlsx 或 .xls（97-2003）。");
  XlsReader rd(st);
  Rec r;
  // ---------------- globals
  std::vector<std::wstring> sst;
  std::vector<Font> fonts;
  std::map<int, std::wstring> fmts;
  struct Xf { int font, fmt, align, valign; bool wrap, border; int fls, fore; };
  std::vector<Xf> xfs;
  std::vector<uint32_t> pal;
  struct BSheet { std::wstring name; uint32_t pos; int type; };
  std::vector<BSheet> bsheets;
  struct SupBook { bool self = false; std::vector<std::wstring> names; };
  std::vector<SupBook> supbooks;
  struct Xti { int sb, first, last; };
  std::vector<Xti> xtis;
  std::vector<std::wstring> names;
  bool date1904 = false;
  int activeTab = 0;
  while (rd.Next(r)) {
    Cursor c(r);
    if (r.type == 0x0A) break;  // EOF of globals
    switch (r.type) {
      case 0x2F: return fail(L"This workbook is password-protected (encrypted) and cannot be opened.", L"此工作簿受密码保护（已加密），无法打开。");
      case 0x22: date1904 = c.U16() != 0; break;
      case 0x3D: if (r.d.size() >= 12) activeTab = R16(&r.d[10]); break;
      case 0x85: {  // BOUNDSHEET
        BSheet b;
        b.pos = c.U32();
        c.U8();
        b.type = c.U8();
        b.name = c.XLString(false);
        bsheets.push_back(b);
        break;
      }
      case 0xFC: {  // SST
        c.U32();
        uint32_t n = c.U32();
        sst.reserve(std::min<uint32_t>(n, 1000000));
        for (uint32_t i = 0; i < n && c.pos < r.d.size(); i++) sst.push_back(c.XLString(true));
        break;
      }
      case 0x31: {  // FONT
        Font f;
        int h = c.U16(), grbit = c.U16(), icv = c.U16(), bls = c.U16();
        c.U16();
        int uls = c.U8();
        c.U8(); c.U8(); c.U8();
        f.name = c.XLString(false);
        f.size = std::max(1, (h + 10) / 20);
        f.i = (grbit & 2) != 0;
        f.s = (grbit & 8) != 0;
        f.b = bls >= 700;
        f.u = uls != 0;
        f.color = icv;  // resolved after the palette is known
        fonts.push_back(f);
        if (fonts.size() == 4) fonts.push_back(Font());  // font index 4 does not exist in BIFF
        break;
      }
      case 0x41E: {  // FORMAT
        int id = c.U16();
        fmts[id] = c.XLString(true);
        break;
      }
      case 0xE0: {  // XF
        if (r.d.size() < 20) break;
        const uint8_t* p = r.d.data();
        Xf x;
        x.font = R16(p);
        x.fmt = R16(p + 2);
        int alc = p[6] & 7;
        x.align = alc == 1 ? 1 : (alc == 2 || alc == 6) ? 2 : alc == 3 ? 3 : 0;
        int v = (p[6] >> 4) & 7;
        x.valign = v == 0 ? 0 : v == 1 ? 1 : 2;
        x.wrap = (p[6] & 8) != 0;
        uint32_t b1 = R32(p + 10), b2 = R32(p + 14);
        x.border = (b1 & 0xFFFF) != 0;
        x.fls = (b2 >> 26) & 0x3F;
        x.fore = R16(p + 18) & 0x7F;
        xfs.push_back(x);
        break;
      }
      case 0x92: {  // PALETTE
        int n = c.U16();
        for (int i = 0; i < n && c.Left(4); i++) {
          uint32_t v = c.U32();
          pal.push_back(((v & 0xFF) << 16) | (v & 0xFF00) | ((v >> 16) & 0xFF));
        }
        break;
      }
      case 0x1AE: {  // SUPBOOK
        SupBook sb;
        if (r.d.size() >= 4 && R16(&r.d[2]) == 0x0401) sb.self = true;
        supbooks.push_back(sb);
        break;
      }
      case 0x23: {  // EXTERNNAME
        if (supbooks.empty()) break;
        c.U16(); c.U32();
        supbooks.back().names.push_back(c.XLString(false));
        break;
      }
      case 0x17: {  // EXTERNSHEET
        int n = c.U16();
        for (int i = 0; i < n && c.Left(6); i++) {
          Xti x;
          x.sb = c.U16();
          x.first = (int16_t)c.U16();
          x.last = (int16_t)c.U16();
          xtis.push_back(x);
        }
        break;
      }
      case 0x18: {  // NAME
        uint16_t grbit = c.U16();
        c.U8();
        int cch = c.U8();
        c.U16(); c.U16(); c.U16();
        c.U8(); c.U8(); c.U8(); c.U8();
        uint8_t fl = c.U8();
        std::wstring nm = c.Chars(cch, (fl & 1) != 0);
        if ((grbit & 0x20) && !nm.empty()) {  // built-in names
          static const wchar_t* bn[] = {L"Consolidate_Area", L"Auto_Open", L"Auto_Close", L"Extract", L"Database", L"Criteria", L"Print_Area",
                                        L"Print_Titles", L"Recorder", L"Data_Form", L"Auto_Activate", L"Auto_Deactivate", L"Sheet_Title", L"_FilterDatabase"};
          int k = nm[0];
          nm = k < 14 ? bn[k] : L"_Builtin";
        }
        names.push_back(nm);
        break;
      }
    }
  }
  // resolve fonts and styles
  for (auto& f : fonts) {
    int icv = f.color;
    f.color = (icv == 0x7FFF || icv == 64 || icv == 8 || icv == 0) ? -1 : PaletteColor(pal, icv);
    if (f.color == 0) f.color = -1;
  }
  if (!fonts.empty() && !fonts[0].name.empty()) wb.defFont = fonts[0].name;
  std::vector<int> xfMap;
  for (auto& x : xfs) {
    CellStyle s;
    if (x.font >= 0 && x.font < (int)fonts.size()) {
      const Font& f = fonts[x.font];
      s.b = f.b; s.i = f.i; s.u = f.u; s.strike = f.s; s.color = f.color; s.sizePt = f.size;
      if (f.name != wb.defFont) s.font = f.name;
    }
    s.fmt = fmts.count(x.fmt) ? fmts[x.fmt] : BuiltinFmt(x.fmt);
    s.align = x.align;
    s.valign = x.valign;
    s.wrap = x.wrap;
    s.border = x.border;
    if (x.fls != 0 && x.fore != 64) s.fill = PaletteColor(pal, x.fore);
    if (s.fill != -1 && x.fls == 1 && s.fill == (int)RGB(255, 255, 255) && x.fore == 9) s.fill = -1;
    xfMap.push_back(wb.StyleIndex(s));
  }
  // EXTERNSHEET index -> sheet name; NameX lookup by supbook
  std::vector<std::wstring> sheetOfXti, externNames;
  std::vector<std::wstring> allSheetNames;
  for (auto& b : bsheets) allSheetNames.push_back(b.name);
  for (auto& x : xtis) {
    std::wstring nm = L"#REF";
    if (x.sb >= 0 && x.sb < (int)supbooks.size() && supbooks[x.sb].self && x.first >= 0 && x.first < (int)allSheetNames.size()) {
      nm = allSheetNames[x.first];
      if (x.last != x.first && x.last >= 0 && x.last < (int)allSheetNames.size()) nm += L":" + allSheetNames[x.last];
    }
    sheetOfXti.push_back(nm);
  }
  // External names are addressed per EXTERNSHEET entry; flatten as "xti*65536 + index".
  std::vector<std::wstring> flatExtern;
  for (size_t i = 0; i < xtis.size(); i++) {
    int sb = xtis[i].sb;
    if (sb >= 0 && sb < (int)supbooks.size())
      for (auto& n : supbooks[sb].names) flatExtern.push_back(Fmt(L"%u|", (unsigned)i) + n);
  }
  externNames = flatExtern;
  // ---------------- sheets
  for (size_t si = 0; si < bsheets.size(); si++) {
    const BSheet& b = bsheets[si];
    if (b.type != 0) continue;  // charts / macro sheets are skipped
    if (b.pos + 8 > st.size() || R16(&st[b.pos]) != 0x809) continue;
    Sheet sh;
    sh.name = b.name;
    rd.Seek(b.pos);
    rd.Next(r);  // BOF
    int depth = 0;
    struct ShrFmla { int r1, r2, c1, c2; std::vector<uint8_t> rgce; };
    std::vector<ShrFmla> shared;
    std::vector<std::pair<int, int>> expCells;     // cells whose formula is ptgExp
    std::map<uint64_t, std::pair<int, int>> expRef;  // cell -> (row, col) of the shared formula origin
    int lastFormulaR = -1, lastFormulaC = -1;
    bool frozen = false;
    int paneX = 0, paneY = 0;
    auto styleOf = [&](int ixfe) { return ixfe >= 0 && ixfe < (int)xfMap.size() ? xfMap[ixfe] : 0; };
    auto put = [&](int row, int col, Cell&& cell) {
      if (row < 0 || col < 0) return;
      if (date1904 && cell.v.t == Value::Num && IsDateFmt(wb.styles[cell.style].fmt)) cell.v.n += 1462;
      if (cell.input.empty()) SetLiteralInput(cell);
      if (cell.input.empty() && cell.style == 0) return;
      sh.cells[CellKey(row, col)] = std::move(cell);
    };
    while (rd.Next(r)) {
      if (r.type == 0x809) { depth++; continue; }  // embedded chart substream
      if (r.type == 0x0A) { if (depth == 0) break; depth--; continue; }
      if (depth > 0) continue;
      Cursor c(r);
      const uint8_t* p = r.d.data();
      size_t n = r.d.size();
      switch (r.type) {
        case 0xFD: if (n >= 10) {  // LABELSST
            Cell cell;
            cell.style = styleOf(R16(p + 4));
            uint32_t k = R32(p + 6);
            cell.v = Value::Text(k < sst.size() ? sst[k] : L"");
            put(R16(p), R16(p + 2), std::move(cell));
          }
          break;
        case 0x204: if (n >= 8) {  // LABEL
            c.pos = 6;
            Cell cell;
            cell.style = styleOf(R16(p + 4));
            cell.v = Value::Text(c.XLString(true));
            put(R16(p), R16(p + 2), std::move(cell));
          }
          break;
        case 0x203: if (n >= 14) {  // NUMBER
            Cell cell;
            cell.style = styleOf(R16(p + 4));
            cell.v = Value::Number(RDbl(p + 6));
            put(R16(p), R16(p + 2), std::move(cell));
          }
          break;
        case 0x27E: if (n >= 10) {  // RK
            Cell cell;
            cell.style = styleOf(R16(p + 4));
            cell.v = Value::Number(RkToDouble(R32(p + 6)));
            put(R16(p), R16(p + 2), std::move(cell));
          }
          break;
        case 0xBD: if (n >= 6) {  // MULRK
            int row = R16(p), col = R16(p + 2);
            for (size_t o = 4; o + 6 <= n - 2; o += 6, col++) {
              Cell cell;
              cell.style = styleOf(R16(p + o));
              cell.v = Value::Number(RkToDouble(R32(p + o + 2)));
              put(row, col, std::move(cell));
            }
          }
          break;
        case 0x201: if (n >= 6) {  // BLANK
            Cell cell;
            cell.style = styleOf(R16(p + 4));
            put(R16(p), R16(p + 2), std::move(cell));
          }
          break;
        case 0xBE: if (n >= 6) {  // MULBLANK
            int row = R16(p), col = R16(p + 2);
            for (size_t o = 4; o + 2 <= n - 2; o += 2, col++) {
              Cell cell;
              cell.style = styleOf(R16(p + o));
              put(row, col, std::move(cell));
            }
          }
          break;
        case 0x205: if (n >= 8) {  // BOOLERR
            Cell cell;
            cell.style = styleOf(R16(p + 4));
            cell.v = p[7] ? Value::Error(ErrText(p[6])) : Value::Boolean(p[6] != 0);
            put(R16(p), R16(p + 2), std::move(cell));
          }
          break;
        case 0x06: if (n >= 22) {  // FORMULA
            int row = R16(p), col = R16(p + 2);
            Cell cell;
            cell.style = styleOf(R16(p + 4));
            const uint8_t* res = p + 6;
            bool pendingString = false;
            if (R16(res + 6) == 0xFFFF) {
              switch (res[0]) {
                case 0: pendingString = true; cell.v = Value::Text(L""); break;
                case 1: cell.v = Value::Boolean(res[2] != 0); break;
                case 2: cell.v = Value::Error(ErrText(res[2])); break;
                default: cell.v = Value::Text(L""); break;
              }
            } else cell.v = Value::Number(RDbl(res));
            size_t cce = R16(p + 20);
            std::wstring f;
            if (cce >= 5 && 22 + cce <= n && p[22] == 0x01) {  // ptgExp: shared / array formula
              expRef[CellKey(row, col)] = {R16(p + 23), R16(p + 25)};
            } else if (22 + cce <= n) {
              bool ok = false;
              f = BiffFormulaToText(p + 22, cce, row, col, sheetOfXti, names, externNames, &ok);
              if (ok) cell.input = L"=" + f;
            }
            if (pendingString) {
              // the cached text follows in a STRING record
              size_t save = rd.Pos();
              Rec sr;
              while (rd.Next(sr)) {
                if (sr.type == 0x207) { Cursor sc(sr); cell.v = Value::Text(sc.XLString(true)); break; }
                if (sr.type != 0x4BC && sr.type != 0x221 && sr.type != 0x236) { rd.Seek(save); break; }
                // shared/array formula definitions may precede STRING
                if (sr.type == 0x4BC && sr.d.size() >= 10) {
                  ShrFmla sf{R16(&sr.d[0]), R16(&sr.d[2]), sr.d[4], sr.d[5], {}};
                  size_t sc = R16(&sr.d[8]);
                  if (10 + sc <= sr.d.size()) sf.rgce.assign(sr.d.begin() + 10, sr.d.begin() + 10 + sc);
                  shared.push_back(sf);
                } else if (sr.type == 0x221 && sr.d.size() >= 14) {
                  ShrFmla sf{R16(&sr.d[0]), R16(&sr.d[2]), sr.d[4], sr.d[5], {}};
                  size_t sc = R16(&sr.d[12]);
                  if (14 + sc <= sr.d.size()) sf.rgce.assign(sr.d.begin() + 14, sr.d.begin() + 14 + sc);
                  shared.push_back(sf);
                }
                save = rd.Pos();
              }
            }
            lastFormulaR = row;
            lastFormulaC = col;
            put(row, col, std::move(cell));
          }
          break;
        case 0x4BC: if (n >= 10) {  // SHRFMLA
            ShrFmla sf{R16(p), R16(p + 2), p[4], p[5], {}};
            size_t cce = R16(p + 8);
            if (10 + cce <= n) sf.rgce.assign(p + 10, p + 10 + cce);
            shared.push_back(sf);
          }
          break;
        case 0x221: if (n >= 14) {  // ARRAY
            ShrFmla sf{R16(p), R16(p + 2), p[4], p[5], {}};
            size_t cce = R16(p + 12);
            if (14 + cce <= n) sf.rgce.assign(p + 14, p + 14 + cce);
            shared.push_back(sf);
          }
          break;
        case 0x7D: if (n >= 10) {  // COLINFO
            int c1 = R16(p), c2 = std::min<int>(R16(p + 2), 255);
            int w = R16(p + 4);
            bool hidden = (R16(p + 8) & 1) != 0;
            int px = hidden ? 0 : std::max(0, (int)(w / 256.0 * 7 + 0.5));
            for (int k = c1; k <= c2; k++) sh.colW[k] = px;
          }
          break;
        case 0x99: if (n >= 2) sh.defColW = std::max(8, (int)(R16(p) / 256.0 * 7 + 0.5)); break;  // STANDARDWIDTH
        case 0x55: if (n >= 2) sh.defColW = std::max(8, R16(p) * 7 + 8); break;                 // DEFCOLWIDTH
        case 0x225: if (n >= 4) { int tw = R16(p + 2) & 0x7FFF; if (tw > 0) sh.defRowH = std::max(8, (tw + 7) / 15); } break;
        case 0x208: if (n >= 16) {  // ROW
            int row = R16(p), tw = R16(p + 6) & 0x7FFF;
            uint16_t fl = R16(p + 12);
            if (fl & 0x20) sh.rowH[row] = 0;
            else if ((fl & 0x40) && tw > 0) sh.rowH[row] = std::max(1, (tw + 7) / 15);
          }
          break;
        case 0xE5: {  // MERGECELLS
          int cnt = c.U16();
          for (int k = 0; k < cnt && c.Left(8); k++) {
            Merge m;
            m.r1 = c.U16(); m.r2 = c.U16(); m.c1 = c.U16(); m.c2 = c.U16();
            sh.merges.push_back(m);
          }
          break;
        }
        case 0x23E: if (n >= 2) {  // WINDOW2
            uint16_t g = R16(p);
            sh.showGrid = (g & 2) != 0;
            frozen = (g & 8) != 0;
          }
          break;
        case 0x41: if (n >= 4) { paneX = R16(p); paneY = R16(p + 2); } break;  // PANE
      }
    }
    (void)lastFormulaR; (void)lastFormulaC;
    if (frozen) { sh.freezeCols = paneX; sh.freezeRows = paneY; }
    // shared formulas
    for (auto& kv : expRef) {
      int row = (int)(kv.first >> 20), col = (int)(kv.first & 0xFFFFF);
      for (auto& sf : shared) {
        if (row < sf.r1 || row > sf.r2 || col < sf.c1 || col > sf.c2) continue;
        if (sf.r1 != kv.second.first || sf.c1 != kv.second.second) continue;
        bool ok = false;
        std::wstring f = BiffFormulaToText(sf.rgce.data(), sf.rgce.size(), row, col, sheetOfXti, names, externNames, &ok);
        Cell* cell = sh.Get(row, col);
        if (ok && cell) cell->input = L"=" + f;
        break;
      }
    }
    wb.sheets.push_back(std::move(sh));
  }
  if (wb.sheets.empty()) return fail(L"The workbook has no worksheets.", L"工作簿中没有工作表。");
  int act = 0, idx = 0;
  for (size_t si = 0; si < bsheets.size(); si++) {
    if (bsheets[si].type != 0) continue;
    if ((int)si == activeTab) act = idx;
    idx++;
  }
  wb.active = std::min<int>(act, (int)wb.sheets.size() - 1);
  wb.Recalc();
  return true;
}

// ------------------------------------------------------------------ formula decompiler

namespace {

struct FnInfo { int id; const wchar_t* name; int argc; };  // argc -1 = variable only
const FnInfo kFns[] = {
    {0, L"COUNT", -1}, {1, L"IF", -1}, {2, L"ISNA", 1}, {3, L"ISERROR", 1}, {4, L"SUM", -1}, {5, L"AVERAGE", -1}, {6, L"MIN", -1}, {7, L"MAX", -1},
    {8, L"ROW", -1}, {9, L"COLUMN", -1}, {10, L"NA", 0}, {11, L"NPV", -1}, {12, L"STDEV", -1}, {13, L"DOLLAR", -1}, {14, L"FIXED", -1},
    {15, L"SIN", 1}, {16, L"COS", 1}, {17, L"TAN", 1}, {18, L"ATAN", 1}, {19, L"PI", 0}, {20, L"SQRT", 1}, {21, L"EXP", 1}, {22, L"LN", 1},
    {23, L"LOG10", 1}, {24, L"ABS", 1}, {25, L"INT", 1}, {26, L"SIGN", 1}, {27, L"ROUND", 2}, {28, L"LOOKUP", -1}, {29, L"INDEX", -1},
    {30, L"REPT", 2}, {31, L"MID", 3}, {32, L"LEN", 1}, {33, L"VALUE", 1}, {34, L"TRUE", 0}, {35, L"FALSE", 0}, {36, L"AND", -1},
    {37, L"OR", -1}, {38, L"NOT", 1}, {39, L"MOD", 2}, {40, L"DCOUNT", 3}, {41, L"DSUM", 3}, {42, L"DAVERAGE", 3}, {43, L"DMIN", 3},
    {44, L"DMAX", 3}, {45, L"DSTDEV", 3}, {46, L"VAR", -1}, {47, L"DVAR", 3}, {48, L"TEXT", 2}, {49, L"LINEST", -1}, {50, L"TREND", -1},
    {51, L"LOGEST", -1}, {52, L"GROWTH", -1}, {56, L"PV", -1}, {57, L"FV", -1}, {58, L"NPER", -1}, {59, L"PMT", -1}, {60, L"RATE", -1},
    {61, L"MIRR", 3}, {62, L"IRR", -1}, {63, L"RAND", 0}, {64, L"MATCH", -1}, {65, L"DATE", 3}, {66, L"TIME", 3}, {67, L"DAY", 1},
    {68, L"MONTH", 1}, {69, L"YEAR", 1}, {70, L"WEEKDAY", -1}, {71, L"HOUR", 1}, {72, L"MINUTE", 1}, {73, L"SECOND", 1}, {74, L"NOW", 0},
    {75, L"AREAS", 1}, {76, L"ROWS", 1}, {77, L"COLUMNS", 1}, {78, L"OFFSET", -1}, {82, L"SEARCH", -1}, {83, L"TRANSPOSE", 1}, {86, L"TYPE", 1},
    {97, L"ATAN2", 2}, {98, L"ASIN", 1}, {99, L"ACOS", 1}, {100, L"CHOOSE", -1}, {101, L"HLOOKUP", -1}, {102, L"VLOOKUP", -1},
    {105, L"ISREF", 1}, {109, L"LOG", -1}, {111, L"CHAR", 1}, {112, L"LOWER", 1}, {113, L"UPPER", 1}, {114, L"PROPER", 1}, {115, L"LEFT", -1},
    {116, L"RIGHT", -1}, {117, L"EXACT", 2}, {118, L"TRIM", 1}, {119, L"REPLACE", 4}, {120, L"SUBSTITUTE", -1}, {121, L"CODE", 1},
    {124, L"FIND", -1}, {125, L"CELL", -1}, {126, L"ISERR", 1}, {127, L"ISTEXT", 1}, {128, L"ISNUMBER", 1}, {129, L"ISBLANK", 1},
    {130, L"T", 1}, {131, L"N", 1}, {140, L"DATEVALUE", 1}, {141, L"TIMEVALUE", 1}, {142, L"SLN", 3}, {143, L"SYD", 4}, {144, L"DDB", -1},
    {148, L"INDIRECT", -1}, {162, L"CLEAN", 1}, {163, L"MDETERM", 1}, {164, L"MINVERSE", 1}, {165, L"MMULT", 2}, {167, L"IPMT", -1},
    {168, L"PPMT", -1}, {169, L"COUNTA", -1}, {183, L"PRODUCT", -1}, {184, L"FACT", 1}, {189, L"DPRODUCT", 3}, {190, L"ISNONTEXT", 1},
    {193, L"STDEVP", -1}, {194, L"VARP", -1}, {195, L"DSTDEVP", 3}, {196, L"DVARP", 3}, {197, L"TRUNC", -1}, {198, L"ISLOGICAL", 1},
    {199, L"DCOUNTA", 3}, {212, L"ROUNDUP", 2}, {213, L"ROUNDDOWN", 2}, {216, L"RANK", -1}, {219, L"ADDRESS", -1}, {220, L"DAYS360", -1},
    {221, L"TODAY", 0}, {222, L"VDB", -1}, {227, L"MEDIAN", -1}, {228, L"SUMPRODUCT", -1}, {229, L"SINH", 1}, {230, L"COSH", 1},
    {231, L"TANH", 1}, {232, L"ASINH", 1}, {233, L"ACOSH", 1}, {234, L"ATANH", 1}, {235, L"DGET", 3}, {244, L"INFO", 1}, {247, L"DB", -1},
    {252, L"FREQUENCY", 2}, {261, L"ERROR.TYPE", 1}, {269, L"AVEDEV", -1}, {270, L"BETADIST", -1}, {271, L"GAMMALN", 1}, {272, L"BETAINV", -1},
    {273, L"BINOMDIST", 4}, {274, L"CHIDIST", 2}, {275, L"CHIINV", 2}, {276, L"COMBIN", 2}, {277, L"CONFIDENCE", 3}, {278, L"CRITBINOM", 3},
    {279, L"EVEN", 1}, {280, L"EXPONDIST", 3}, {281, L"FDIST", 3}, {282, L"FINV", 3}, {283, L"FISHER", 1}, {284, L"FISHERINV", 1},
    {285, L"FLOOR", 2}, {286, L"GAMMADIST", 4}, {287, L"GAMMAINV", 3}, {288, L"CEILING", 2}, {289, L"HYPGEOMDIST", 4}, {290, L"LOGNORMDIST", 3},
    {291, L"LOGINV", 3}, {292, L"NEGBINOMDIST", 3}, {293, L"NORMDIST", 4}, {294, L"NORMSDIST", 1}, {295, L"NORMINV", 3}, {296, L"NORMSINV", 1},
    {297, L"STANDARDIZE", 3}, {298, L"ODD", 1}, {299, L"PERMUT", 2}, {300, L"POISSON", 3}, {301, L"TDIST", 3}, {302, L"WEIBULL", 4},
    {303, L"SUMXMY2", 2}, {304, L"SUMX2MY2", 2}, {305, L"SUMX2PY2", 2}, {306, L"CHITEST", 2}, {307, L"CORREL", 2}, {308, L"COVAR", 2},
    {309, L"FORECAST", 3}, {310, L"FTEST", 2}, {311, L"INTERCEPT", 2}, {312, L"PEARSON", 2}, {313, L"RSQ", 2}, {314, L"STEYX", 2},
    {315, L"SLOPE", 2}, {316, L"TTEST", 4}, {317, L"PROB", -1}, {318, L"DEVSQ", -1}, {319, L"GEOMEAN", -1}, {320, L"HARMEAN", -1},
    {321, L"SUMSQ", -1}, {322, L"KURT", -1}, {323, L"SKEW", -1}, {324, L"ZTEST", -1}, {325, L"LARGE", 2}, {326, L"SMALL", 2},
    {327, L"QUARTILE", 2}, {328, L"PERCENTILE", 2}, {329, L"PERCENTRANK", -1}, {330, L"MODE", -1}, {331, L"TRIMMEAN", 2}, {332, L"TINV", 2},
    {336, L"CONCATENATE", -1}, {337, L"POWER", 2}, {342, L"RADIANS", 1}, {343, L"DEGREES", 1}, {344, L"SUBTOTAL", -1}, {345, L"SUMIF", -1},
    {346, L"COUNTIF", 2}, {347, L"COUNTBLANK", 1}, {350, L"ISPMT", 4}, {351, L"DATEDIF", 3}, {354, L"ROMAN", -1}, {358, L"GETPIVOTDATA", -1},
    {359, L"HYPERLINK", -1}, {361, L"AVERAGEA", -1}, {362, L"MAXA", -1}, {363, L"MINA", -1}, {364, L"STDEVPA", -1}, {365, L"VARPA", -1},
    {366, L"STDEVA", -1}, {367, L"VARA", -1}};

const FnInfo* FindFn(int id) {
  for (auto& f : kFns) if (f.id == id) return &f;
  return nullptr;
}

std::wstring ColLetters(int c) {
  std::wstring s;
  c++;
  while (c > 0) { int m = (c - 1) % 26; s.insert(s.begin(), (wchar_t)(L'A' + m)); c = (c - 1) / 26; }
  return s;
}

std::wstring QuoteSheet(const std::wstring& s) {
  bool plain = !s.empty() && !iswdigit(s[0]);
  for (wchar_t c : s) if (!(iswalnum(c) || c == L'_' || c == L'.' || c > 0x7F)) plain = false;
  if (plain) return s;
  std::wstring q = L"'";
  for (wchar_t c : s) { if (c == L'\'') q += L"''"; else q += c; }
  return q + L"'";
}

}  // namespace

std::wstring BiffFormulaToText(const uint8_t* p, size_t n, int baseR, int baseC, const std::vector<std::wstring>& sheetOfXti,
                               const std::vector<std::wstring>& names, const std::vector<std::wstring>& externNames, bool* ok) {
  std::vector<std::wstring> st;
  *ok = false;
  size_t i = 0;
  auto ref = [&](uint16_t rw, uint16_t col, bool relN) {
    bool rRel = (col & 0x8000) != 0, cRel = (col & 0x4000) != 0;
    int r = rw, c = col & 0x3FFF;
    if (relN) {
      if (rRel) r = (int16_t)rw + baseR;
      if (cRel) c = (int8_t)(col & 0xFF) + baseC;
      r = ((r % 65536) + 65536) % 65536;
      c = ((c % 256) + 256) % 256;
    }
    return std::wstring(cRel ? L"" : L"$") + ColLetters(c) + (rRel ? L"" : L"$") + std::to_wstring(r + 1);
  };
  auto pop = [&](std::wstring& out) { if (st.empty()) return false; out = st.back(); st.pop_back(); return true; };
  while (i < n) {
    uint8_t t = p[i++];
    uint8_t base = t < 0x20 ? t : (uint8_t)((t & 0x1F) | 0x20);
    auto need = [&](size_t k) { return i + k <= n; };
    switch (base) {
      case 0x03: case 0x04: case 0x05: case 0x06: case 0x07: case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x0C: case 0x0D: case 0x0E:
      case 0x0F: case 0x10: case 0x11: {
        static const wchar_t* ops[] = {L"+", L"-", L"*", L"/", L"^", L"&", L"<", L"<=", L"=", L">=", L">", L"<>", L" ", L",", L":"};
        std::wstring a, b;
        if (!pop(b) || !pop(a)) return L"";
        if (base == 0x10) st.push_back(a + L"," + b);
        else st.push_back(a + ops[base - 3] + b);
        break;
      }
      case 0x12: case 0x13: case 0x14: {
        std::wstring a;
        if (!pop(a)) return L"";
        st.push_back(base == 0x12 ? L"+" + a : base == 0x13 ? L"-" + a : a + L"%");
        break;
      }
      case 0x15: { std::wstring a; if (!pop(a)) return L""; st.push_back(L"(" + a + L")"); break; }
      case 0x16: st.push_back(L""); break;
      case 0x17: {
        if (!need(2)) return L"";
        int cch = p[i], fl = p[i + 1];
        i += 2;
        std::wstring s;
        for (int k = 0; k < cch; k++) {
          if (fl & 1) { if (!need(2)) return L""; s += (wchar_t)R16(p + i); i += 2; }
          else { if (!need(1)) return L""; s += (wchar_t)p[i++]; }
        }
        std::wstring q = L"\"";
        for (wchar_t c : s) { if (c == L'"') q += L"\"\""; else q += c; }
        st.push_back(q + L"\"");
        break;
      }
      case 0x19: {  // ptgAttr
        if (!need(3)) return L"";
        uint8_t g = p[i];
        uint16_t w = R16(p + i + 1);
        i += 3;
        if (g & 0x04) i += 2 * (w + 1);  // tAttrChoose jump table
        else if (g & 0x10) { std::wstring a; if (!pop(a)) return L""; st.push_back(L"SUM(" + a + L")"); }
        break;
      }
      case 0x1C: if (!need(1)) return L""; st.push_back(ErrText(p[i++])); break;
      case 0x1D: if (!need(1)) return L""; st.push_back(p[i++] ? L"TRUE" : L"FALSE"); break;
      case 0x1E: if (!need(2)) return L""; st.push_back(std::to_wstring(R16(p + i))); i += 2; break;
      case 0x1F: {
        if (!need(8)) return L"";
        wchar_t buf[64];
        swprintf(buf, 64, L"%.15g", RDbl(p + i));
        i += 8;
        st.push_back(buf);
        break;
      }
      case 0x21: case 0x22: {  // ptgFunc / ptgFuncVar
        int argc, id;
        if (base == 0x21) {
          if (!need(2)) return L"";
          id = R16(p + i) & 0x7FFF;
          i += 2;
          const FnInfo* f = FindFn(id);
          if (!f || f->argc < 0) return L"";
          argc = f->argc;
        } else {
          if (!need(3)) return L"";
          argc = p[i] & 0x7F;
          id = R16(p + i + 1) & 0x7FFF;
          i += 3;
        }
        if ((int)st.size() < argc) return L"";
        std::vector<std::wstring> args(st.end() - argc, st.end());
        st.resize(st.size() - argc);
        std::wstring name;
        if (id == 255) {  // add-in / newer function: first argument is its name
          if (args.empty()) return L"";
          name = args[0];
          args.erase(args.begin());
          if (name.rfind(L"_xlfn.", 0) == 0) name = name.substr(6);
        } else {
          const FnInfo* f = FindFn(id);
          if (!f) return L"";
          name = f->name;
        }
        std::wstring s = name + L"(";
        for (size_t k = 0; k < args.size(); k++) s += (k ? L"," : L"") + args[k];
        st.push_back(s + L")");
        break;
      }
      case 0x23: {  // ptgName
        if (!need(4)) return L"";
        uint32_t k = R32(p + i);
        i += 4;
        if (k == 0 || k > names.size()) return L"";
        st.push_back(names[k - 1]);
        break;
      }
      case 0x24: case 0x2C: {  // ptgRef / ptgRefN
        if (!need(4)) return L"";
        st.push_back(ref(R16(p + i), R16(p + i + 2), base == 0x2C));
        i += 4;
        break;
      }
      case 0x25: case 0x2D: {  // ptgArea / ptgAreaN
        if (!need(8)) return L"";
        std::wstring a = ref(R16(p + i), R16(p + i + 4), base == 0x2D), b = ref(R16(p + i + 2), R16(p + i + 6), base == 0x2D);
        i += 8;
        st.push_back(a + L":" + b);
        break;
      }
      case 0x26: case 0x27: if (!need(6)) return L""; i += 6; break;  // ptgMemArea / MemErr: tokens follow
      case 0x28: case 0x29: if (!need(2)) return L""; i += 2; break;  // ptgMemNoMem / MemFunc
      case 0x2A: if (!need(4)) return L""; i += 4; st.push_back(L"#REF!"); break;
      case 0x2B: if (!need(8)) return L""; i += 8; st.push_back(L"#REF!"); break;
      case 0x39: {  // ptgNameX
        if (!need(6)) return L"";
        uint16_t x = R16(p + i);
        uint32_t k = R32(p + i + 2);
        i += 6;
        std::wstring nm;
        std::wstring prefix = Fmt(L"%u|", (unsigned)x);
        uint32_t cnt = 0;
        for (auto& e : externNames)
          if (e.rfind(prefix, 0) == 0 && ++cnt == k) { nm = e.substr(prefix.size()); break; }
        if (nm.empty()) return L"";
        st.push_back(nm);
        break;
      }
      case 0x3A: case 0x3C: {  // ptgRef3d / ptgRefErr3d
        if (!need(6)) return L"";
        uint16_t x = R16(p + i);
        std::wstring sh = x < sheetOfXti.size() ? sheetOfXti[x] : L"#REF";
        std::wstring rf = base == 0x3C ? L"#REF!" : ref(R16(p + i + 2), R16(p + i + 4), false);
        i += 6;
        st.push_back(base == 0x3C ? rf : QuoteSheet(sh) + L"!" + rf);
        break;
      }
      case 0x3B: case 0x3D: {  // ptgArea3d / ptgAreaErr3d
        if (!need(10)) return L"";
        uint16_t x = R16(p + i);
        std::wstring sh = x < sheetOfXti.size() ? sheetOfXti[x] : L"#REF";
        std::wstring a = ref(R16(p + i + 2), R16(p + i + 6), false), b = ref(R16(p + i + 4), R16(p + i + 8), false);
        i += 10;
        st.push_back(base == 0x3D ? L"#REF!" : QuoteSheet(sh) + L"!" + a + L":" + b);
        break;
      }
      default: return L"";  // ptgExp, ptgTbl, ptgArray and unknown tokens: keep the cached value only
    }
  }
  if (st.size() != 1) return L"";
  *ok = true;
  return st[0];
}

}  // namespace qcsd
