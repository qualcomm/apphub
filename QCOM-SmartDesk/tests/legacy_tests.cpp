// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// Unit tests for the OLE2 compound file reader/writer and the BIFF8 (.xls) importer.
#include "../src/common/cfb.h"
#include "../src/sheet/sheet.h"
#include <cstdio>
#include <cstring>

namespace qcsd {
bool ReadXls(const bytes& data, Workbook& wb, std::wstring* err);
std::wstring BiffFormulaToText(const uint8_t* p, size_t n, int baseR, int baseC, const std::vector<std::wstring>& sheetOfXti,
                               const std::vector<std::wstring>& names, const std::vector<std::wstring>& externNames, bool* ok);
}

using namespace qcsd;

namespace {

struct B {
  bytes d;
  B& u8(int v) { d.push_back((uint8_t)v); return *this; }
  B& u16(int v) { u8(v & 0xFF); return u8((v >> 8) & 0xFF); }
  B& u32(uint32_t v) { u16(v & 0xFFFF); return u16(v >> 16); }
  B& dbl(double x) { uint8_t b[8]; memcpy(b, &x, 8); d.insert(d.end(), b, b + 8); return *this; }
  B& raw(const bytes& b) { d.insert(d.end(), b.begin(), b.end()); return *this; }
  B& str8(const char* s) { while (*s) u8(*s++); return *this; }
};

// BIFF record
void Rec(bytes& st, int type, const bytes& body) {
  B b;
  b.u16(type).u16((int)body.size()).raw(body);
  st.insert(st.end(), b.d.begin(), b.d.end());
}

std::wstring Formula(const bytes& rgce, int r = 0, int c = 0) {
  bool ok = false;
  std::wstring f = BiffFormulaToText(rgce.data(), rgce.size(), r, c, {L"Sheet1", L"My Data"}, {L"Rate"}, {}, &ok);
  return ok ? f : L"<fail>";
}

}  // namespace

int LegacyUnitTests(int& pass, int& fail) {
  auto check = [&](bool c, const char* what) { if (c) pass++; else { fail++; printf("FAIL legacy: %s\n", what); } };
  // ---- CFB round trip: mini stream, regular sectors, nested storages
  {
    CfbWriter w;
    bytes small(100), mid(4095), big(70000);
    for (size_t i = 0; i < big.size(); i++) big[i] = (uint8_t)(i * 7 + 3);
    for (size_t i = 0; i < small.size(); i++) small[i] = (uint8_t)i;
    for (size_t i = 0; i < mid.size(); i++) mid[i] = (uint8_t)(i ^ 0x5A);
    w.Add(L"WordDocument", big);
    w.Add(L"1Table", small);
    w.Add(L"Mid", mid);
    w.Add(L"ObjectPool/_123/\x01Ole", small);
    w.Add(L"Empty", {});
    bytes f = w.Finish();
    check(IsCfb(f), "cfb signature");
    CfbReader r;
    check(r.Open(f), "cfb open");
    bytes o;
    check(r.Read(L"WordDocument", o) && o == big, "cfb big stream");
    check(r.Read(L"1table", o) && o == small, "cfb mini stream (case-insensitive name)");
    check(r.Read(L"Mid", o) && o == mid, "cfb 4095-byte stream");
    check(r.Read(L"ObjectPool/_123/\x01Ole", o) && o == small, "cfb nested storage path");
    check(r.Read(L"Empty", o) && o.empty(), "cfb empty stream");
    check(!r.Has(L"Missing"), "cfb missing stream");
    check(r.Streams().size() == 5, "cfb stream list");
    bytes trunc(f.begin(), f.begin() + 700);
    CfbReader r2;
    check(!r2.Open(trunc) || !r2.Read(L"WordDocument", o), "cfb truncated file rejected");
    bytes garbage(4096, 0x41);
    check(!CfbReader().Open(garbage), "cfb garbage rejected");
  }
  // ---- OfficeArt BLIP
  {
    B blip;
    bytes png = {0x89, 'P', 'N', 'G', 13, 10, 26, 10, 1, 2, 3};
    blip.u16(0x6E0 << 4).u16(0xF01E).u32((uint32_t)(16 + 1 + png.size()));
    for (int i = 0; i < 16; i++) blip.u8(i);
    blip.u8(0xFF).raw(png);
    bytes img;
    std::string ext;
    size_t used = 0;
    check(ParseOfficeArtBlip(blip.d.data(), blip.d.size(), img, ext, &used) && ext == "png" && img == png && used == blip.d.size(), "blip png");
  }
  // ---- formula decompiler
  {
    check(Formula({0x44, 1, 0, 1, 0xC0, 0x1E, 5, 0, 0x03}) == L"B2+5", "ptgRef + ptgInt + ptgAdd");
    check(Formula({0x25, 0, 0, 9, 0, 0, 0xC0, 0, 0xC0, 0x19, 0x10, 0, 0}) == L"SUM(A1:A10)", "tAttrSum");
    check(Formula({0x24, 0, 0, 0, 0, 0x1E, 1, 0, 0x0B, 0x17, 2, 0, 'h', 'i', 0x17, 2, 0, 'n', 'o', 0x42, 3, 1, 0}) == L"IF($A$1=1,\"hi\",\"no\")", "IF FuncVar + strings + absolute ref");
    check(Formula({0x5A, 1, 0, 2, 0, 3, 0xC0}) == L"'My Data'!D3", "ptgRef3d with quoted sheet");
    check(Formula({0x23, 1, 0, 0, 0, 0x1F, 0, 0, 0, 0, 0, 0, 0xE0, 0x3F, 0x05}) == L"Rate*0.5", "ptgName + ptgNum");
    check(Formula({0x4C, 0xFF, 0xFF, 0xFF, 0xC0}, 5, 3) == L"C5", "ptgRefN relative to the shared formula cell");
    check(Formula({0x1E, 2, 0, 0x1E, 3, 0, 0x07, 0x15, 0x13}) == L"-(2^3)", "power / paren / unary minus");
    check(Formula({0x41, 0x35, 0x00}) == L"<fail>", "unknown fixed-arg function rejected");
    check(Formula({0x41, 0x4A, 0}) == L"NOW()", "ptgFunc zero args");
  }
  // ---- synthetic BIFF8 workbook
  {
    bytes glob, sheet;
    auto bof = [](bytes& s, int dt) { B b; b.u16(0x600).u16(dt).u16(0).u16(0).u32(0).u32(0); Rec(s, 0x809, b.d); };
    bof(glob, 5);
    {  // FONT x2 (normal, bold red)
      B f;
      f.u16(220).u16(0).u16(0x7FFF).u16(400).u16(0).u8(0).u8(0).u8(0).u8(0).u8(5).u8(0).str8("Arial");
      Rec(glob, 0x31, f.d);
      B g;
      g.u16(280).u16(2).u16(10).u16(700).u16(0).u8(1).u8(0).u8(0).u8(0).u8(5).u8(0).str8("Arial");
      Rec(glob, 0x31, g.d);
    }
    {  // FORMAT 164
      B f;
      f.u16(164).u16(4).u8(0).str8("0.0%");
      Rec(glob, 0x41E, f.d);
    }
    // XF 0: default; XF 1: font 1, format 164, centred, yellow solid fill
    {
      B x;
      x.u16(0).u16(0).u16(0).u8(0x20).u8(0).u8(0).u8(0).u32(0).u32(0).u16(0x40 | (0x41 << 7));
      Rec(glob, 0xE0, x.d);
      B y;
      y.u16(1).u16(164).u16(0).u8(0x22).u8(0).u8(0).u8(0).u32(0x1).u32(1u << 26).u16(13 | (64 << 7));
      Rec(glob, 0xE0, y.d);
    }
    size_t bsPos = glob.size();
    {
      B b;
      b.u32(0).u8(0).u8(0).u8(5).u8(0).str8("Data1");
      Rec(glob, 0x85, b.d);
    }
    {  // SST: "Hello" and a UTF-16 string split by CONTINUE
      B s;
      s.u32(2).u32(2).u16(5).u8(0).str8("Hello").u16(4).u8(1).u16(0x4E2D).u16(0x6587);
      Rec(glob, 0xFC, s.d);
      B c;
      c.u8(0).str8("ok");  // continued characters restart with a flags byte (compressed)
      Rec(glob, 0x3C, c.d);
    }
    Rec(glob, 0x0A, {});
    // sheet substream
    bof(sheet, 0x10);
    { B c; c.u16(0).u16(0).u16(0x0C00).u16(0).u16(0).u16(0); Rec(sheet, 0x7D, c.d); }        // COLINFO A: 12 chars
    { B c; c.u16(0).u16(0).u16(1).u32(0); Rec(sheet, 0xFD, c.d); }                      // A1 = SST[0] styled
    { B c; c.u16(0).u16(1).u16(0).u32(1); Rec(sheet, 0xFD, c.d); }                      // B1 = SST[1]
    { B c; c.u16(1).u16(0).u16(0).dbl(2.5); Rec(sheet, 0x203, c.d); }                   // A2 = 2.5
    { B c; c.u16(1).u16(1).u16(0).u32((uint32_t)(123 << 2) | 2); Rec(sheet, 0x27E, c.d); }  // B2 = 123 (RK int)
    { B c; c.u16(2).u16(0).u16(0).u32((uint32_t)(150 << 2) | 3).u16(0).u32((uint32_t)(7 << 2) | 2).u16(1); Rec(sheet, 0xBD, c.d); }  // MULRK A3=1.5 B3=7
    { B c; c.u16(3).u16(0).u16(0).u8(1).u8(0); Rec(sheet, 0x205, c.d); }                // A4 TRUE
    { B c; c.u16(3).u16(1).u16(0).u8(0x07).u8(1); Rec(sheet, 0x205, c.d); }             // B4 #DIV/0!
    {  // C1 = A2*2 with cached 5
      B c;
      c.u16(0).u16(2).u16(0).dbl(5).u16(0).u32(0).u16(9).u8(0x44).u16(1).u16(0xC000).u8(0x1E).u16(2).u8(0x05);
      Rec(sheet, 0x06, c.d);
    }
    {  // C2 = "x"&"y" string result in STRING record
      B c;
      c.u16(1).u16(2).u16(0).u8(0).u8(0).u8(0).u8(0).u8(0).u8(0).u16(0xFFFF).u16(0).u32(0).u16(9).u8(0x17).u8(1).u8(0).u8('x').u8(0x17).u8(1).u8(0).u8('y').u8(0x08);
      Rec(sheet, 0x06, c.d);
      B s;
      s.u16(2).u8(0).str8("xy");
      Rec(sheet, 0x207, s.d);
    }
    { B m; m.u16(1).u16(5).u16(6).u16(0).u16(1); Rec(sheet, 0xE5, m.d); }               // A6:B7 merged
    { B w; w.u16(0x02 | 0x08).u16(0).u16(0).u16(0).u16(0).u16(0).u32(0); Rec(sheet, 0x23E, w.d); }
    { B p; p.u16(0).u16(1).u16(1).u16(0).u8(2); Rec(sheet, 0x41, p.d); }                // freeze 1 row
    Rec(sheet, 0x0A, {});
    // patch BOUNDSHEET position and build the file
    uint32_t pos = (uint32_t)glob.size();
    memcpy(&glob[bsPos + 4], &pos, 4);
    bytes stream = glob;
    stream.insert(stream.end(), sheet.begin(), sheet.end());
    CfbWriter w;
    w.Add(L"Workbook", stream);
    bytes file = w.Finish();
    Workbook wb;
    std::wstring err;
    bool ok = ReadXls(file, wb, &err);
    check(ok, "xls read");
    if (ok) {
      Sheet& s = wb.sheets[0];
      auto cell = [&](int r, int c) -> const Cell* { return s.Get(r, c); };
      check(wb.sheets.size() == 1 && s.name == L"Data1", "xls sheet name");
      check(cell(0, 0) && cell(0, 0)->v.s == L"Hello", "xls LABELSST");
      check(cell(0, 1) && cell(0, 1)->v.s == L"\u4E2D\u6587ok", "xls SST string across CONTINUE (UTF-16 then compressed)");
      check(cell(1, 0) && cell(1, 0)->v.n == 2.5, "xls NUMBER");
      check(cell(1, 1) && cell(1, 1)->v.n == 123, "xls RK integer");
      check(cell(2, 0) && cell(2, 0)->v.n == 1.5 && cell(2, 1) && cell(2, 1)->v.n == 7, "xls MULRK (x100 flag)");
      check(cell(3, 0) && cell(3, 0)->v.t == Value::Bool && cell(3, 0)->v.n == 1, "xls BOOLERR bool");
      check(cell(3, 1) && cell(3, 1)->v.t == Value::Err && cell(3, 1)->v.s == L"#DIV/0!", "xls BOOLERR error");
      check(cell(0, 2) && cell(0, 2)->input == L"=A2*2" && cell(0, 2)->v.n == 5, "xls FORMULA text + value");
      check(cell(1, 2) && cell(1, 2)->input == L"=\"x\"&\"y\"" && cell(1, 2)->v.s == L"xy", "xls FORMULA string result");
      const CellStyle& st = wb.styles[cell(0, 0)->style];
      check(st.b && st.sizePt == 14 && st.color == (int)RGB(255, 0, 0) && st.u, "xls font (bold 14pt red underline)");
      check(st.fmt == L"0.0%" && st.align == 2 && st.fill == (int)RGB(255, 255, 0) && st.border, "xls XF format/alignment/fill/border");
      check(s.ColW(0) == 84, "xls COLINFO width");
      check(s.merges.size() == 1 && s.merges[0].r1 == 5 && s.merges[0].c2 == 1, "xls MERGECELLS");
      check(s.freezeRows == 1 && s.showGrid, "xls frozen pane + grid");
    }
    bytes notXls = CfbWriter().Finish();
    check(!ReadXls(notXls, wb, &err) && !err.empty(), "xls without workbook stream rejected");
  }
  return fail;
}
