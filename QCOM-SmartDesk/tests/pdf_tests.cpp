// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// Unit tests for the PDF object model (src/pdf/pdfdoc.cpp).
#include "../src/pdf/pdfdoc.h"
#include "../src/pdf/pdfcrypt.h"
#include "../src/pdf/pdftext.h"
#include <cmath>
#include <cstdio>

#define CHECK(c) do { if (c) pass++; else { fail++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

using namespace qcsd::pdf;

static std::string MiniPdf(bool brokenXref) {
  std::string s = "%PDF-1.4\n";
  std::vector<size_t> off;
  auto obj = [&](const std::string& body) { off.push_back(s.size()); s += std::to_string(off.size()) + " 0 obj\n" + body + "\nendobj\n"; };
  obj("<< /Type /Catalog /Pages 2 0 R >>");
  obj("<< /Type /Pages /Kids [3 0 R 5 0 R] /Count 2 /MediaBox [0 0 200 300] /Rotate 90 >>");
  obj("<< /Type /Page /Parent 2 0 R /Contents 4 0 R /Resources << >> >>");
  obj("<< /Length 9 >>\nstream\n0 0 m S\nQ\nendstream");
  obj("<< /Type /Page /Parent 2 0 R /CropBox [10 10 110 210] /Rotate 0 /Info (a\\(b\\)c\\101) /H <48 65 6>  /N /A#20B >>");
  size_t x = s.size();
  s += "xref\n0 6\n0000000000 65535 f \n";
  for (size_t o : off) { char b[32]; snprintf(b, 32, "%010zu 00000 n \n", brokenXref ? o + 7 : o); s += b; }
  s += "trailer\n<< /Size 6 /Root 1 0 R >>\nstartxref\n" + std::to_string(x) + "\n%%EOF\n";
  return s;
}


static std::string Hex(const std::string& s) {
  static const char* H = "0123456789abcdef";
  std::string o;
  for (unsigned char c : s) { o += H[c >> 4]; o += H[c & 15]; }
  return o;
}
static std::string Unhex(const char* h) {
  std::string o;
  for (size_t i = 0; h[i] && h[i + 1]; i += 2) { auto v = [](char c) { return c <= '9' ? c - '0' : (c | 32) - 'a' + 10; }; o += (char)(v(h[i]) * 16 + v(h[i + 1])); }
  return o;
}

// A PDF with a simple (WinAnsi Helvetica) font, a composite Identity-H font with a ToUnicode
// CMap, a form XObject, an outline with a named destination and an info dictionary.
static std::string TextPdf() {
  std::string s = "%PDF-1.7\n";
  std::vector<size_t> off;
  auto obj = [&](const std::string& body) { off.push_back(s.size()); s += std::to_string(off.size()) + " 0 obj\n" + body + "\nendobj\n"; };
  std::string content = "BT /F1 12 Tf 72 700 Td (Hello World) Tj 0 -20 Td [(Sec) 120 (ond)] TJ ET\n"
                        "BT /F2 20 Tf 1 0 0 1 100 600 Tm <00010002> Tj ET\n"
                        "q 1 0 0 1 50 50 cm /X1 Do Q\n"
                        "1 0 0 rg BT /F1 10 Tf 300 700 Td (Red\\050x\\051) Tj ET\n"
                        "0 g BT /F1 12 Tf 72 500 Td (Left) Tj 0 0 1 rg (Right) Tj ET\n";
  std::string cmap = "/CIDInit /ProcSet findresource begin 12 dict begin begincmap\n1 begincodespacerange <0000> <FFFF> endcodespacerange\n"
                     "2 beginbfchar <0001> <4E2D> <0002> <6587> endbfchar\nendcmap CMapName currentdict /CMap defineresource pop end end\n";
  std::string form = "BT /F1 8 Tf 10 10 Td (Inside form) Tj ET";
  obj("<< /Type /Catalog /Pages 2 0 R /Outlines 9 0 R /Names << /Dests 12 0 R >> >>");                       // 1
  obj("<< /Type /Pages /Kids [3 0 R] /Count 1 >>");                                                           // 2
  obj("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents 4 0 R /Resources << /Font << /F1 5 0 R /F2 6 0 R >> /XObject << /X1 8 0 R >> >> >>");  // 3
  obj("<< /Length " + std::to_string(content.size()) + " >>\nstream\n" + content + "\nendstream");         // 4
  obj("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>");                  // 5
  obj("<< /Type /Font /Subtype /Type0 /BaseFont /ABCDEF+SimSun /Encoding /Identity-H /DescendantFonts [7 0 R] /ToUnicode 13 0 R >>");  // 6
  obj("<< /Type /Font /Subtype /CIDFontType2 /BaseFont /ABCDEF+SimSun /CIDSystemInfo << /Registry (Adobe) /Ordering (Identity) /Supplement 0 >> /DW 1000 /W [1 [500 500]] >>");  // 7
  obj("<< /Type /XObject /Subtype /Form /BBox [0 0 200 200] /Resources << /Font << /F1 5 0 R >> >> /Length " + std::to_string(form.size()) + " >>\nstream\n" + form + "\nendstream");  // 8
  obj("<< /Type /Outlines /First 10 0 R /Last 11 0 R /Count 2 >>");                                           // 9
  obj("<< /Title (Chapter 1) /Parent 9 0 R /Next 11 0 R /Dest [3 0 R /XYZ 0 700 0] >>");                    // 10
  obj("<< /Title <FEFF7B2C4E8C7AE0> /Parent 9 0 R /Prev 10 0 R /A << /S /GoTo /D (named) >> >>");           // 11
  obj("<< /Names [(named) [3 0 R /FitH 300]] >>");                                                            // 12
  obj("<< /Length " + std::to_string(cmap.size()) + " >>\nstream\n" + cmap + "\nendstream");                // 13
  obj("<< /Title (Old title) /Author (Someone) >>");                                                          // 14
  size_t x = s.size();
  s += "xref\n0 " + std::to_string(off.size() + 1) + "\n0000000000 65535 f \n";
  for (size_t o : off) { char b[32]; snprintf(b, 32, "%010zu 00000 n \n", o); s += b; }
  s += "trailer\n<< /Size " + std::to_string(off.size() + 1) + " /Root 1 0 R /Info 14 0 R /ID [<0102030405060708090A0B0C0D0E0F10> <0102030405060708090A0B0C0D0E0F10>] >>\nstartxref\n" + std::to_string(x) + "\n%%EOF\n";
  return s;
}

static int PdfFeatureTests(int& pass, int& fail) {
  // ---- primitives (FIPS / RFC test vectors)
  CHECK(Hex(Md5("abc")) == "900150983cd24fb0d6963f7d28e17f72");
  CHECK(Hex(Md5("")) == "d41d8cd98f00b204e9800998ecf8427e");
  CHECK(Hex(Sha256("abc")) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  CHECK(Hex(Sha384("abc")) == "cb00753f45a35e8bb5a03d699ac65007272c32ab0eded1631a8b605a43ff5bed8086072ba1e7cc2358baeca134c825a7");
  CHECK(Hex(Sha512("abc")) == "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f");
  CHECK(Hex(Sha256(std::string(1000, 'a'))) == "41edece42d63e8d9bf515a9ba6932e1c20cbc9f5a5d134645adb5db1b9737ea3");
  CHECK(Hex(Rc4("Key", "Plaintext")) == "bbf316e8d940af0ad3");
  CHECK(Hex(AesEcbEncryptBlock(Unhex("000102030405060708090a0b0c0d0e0f"), Unhex("00112233445566778899aabbccddeeff"))) == "69c4e0d86a7b0430d8cdb78070b4c55a");
  CHECK(Hex(AesEcbEncryptBlock(Unhex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f"), Unhex("00112233445566778899aabbccddeeff"))) == "8ea2b7ca516745bfeafc49904b496089");
  {
    std::string key = RandomBytes(16), iv = RandomBytes(16), pt = "The quick brown fox jumps over the lazy dog", dec;
    std::string ct = AesCbcEncrypt(key, iv, pt, true);
    CHECK(ct.size() == 48 && AesCbcDecrypt(key, iv, ct, true, dec) && dec == pt);
    std::string k32 = RandomBytes(32);
    CHECK(AesCbcDecrypt(k32, iv, AesCbcEncrypt(k32, iv, pt, true), true, dec) && dec == pt);
  }
  // ---- standard security handler: create, then authenticate a fresh copy
  for (const char* method : {"aes256", "aes128", "rc4"}) {
    Security a;
    a.Create(method, "user pw", "owner pw", Unhex("0102030405060708090a0b0c0d0e0f10"));
    Security b = a;
    b.key.clear();
    b.ownerAuth = false;
    CHECK(b.Authenticate("user pw") && b.key == a.key && !b.ownerAuth);
    Security c = a;
    c.key.clear();
    c.ownerAuth = false;
    CHECK(c.Authenticate("owner pw") && c.key == a.key && c.ownerAuth);
    Security d = a;
    d.key.clear();
    CHECK(!d.Authenticate("wrong"));
    std::string enc = a.Encrypt("secret text", 7, 0, false);
    CHECK(enc != "secret text" && b.Decrypt(enc, 7, 0, false) == "secret text");
  }
  // ---- text strings
  CHECK(DecodeTextString(std::string("\xFE\xFF\x4E\x2D\x00\x41", 6)) == L"\u4E2DA");
  CHECK(DecodeTextString("a\x80\xA0") == L"a\u2022\u20AC");
  CHECK(DecodeTextString("\xEF\xBB\xBF\xE4\xB8\xAD") == L"\u4E2D");
  CHECK(MakeTextString(L"abc")->s == "abc" && MakeTextString(L"\u4E2D")->s == std::string("\xFE\xFF\x4E\x2D", 4));
  CHECK(GlyphNameToUnicode("fi") == L"\uFB01" && GlyphNameToUnicode("uni4E2D") == L"\u4E2D" && GlyphNameToUnicode("a.sc") == L"a" && GlyphNameToUnicode("f_f") == L"ff");
  CHECK(GlyphNameToUnicode("eacute") == L"\u00E9" && GlyphNameToUnicode("u1F600").size() == 2);
  // ---- text extraction
  Document d;
  CHECK(d.Load(TextPdf()));
  if (d.pages.size() == 1) {
    PageText t = ExtractText(d, d.pages[0]);
    CHECK(t.text.find(L"Hello World") != std::wstring::npos);
    CHECK(t.text.find(L"Second") != std::wstring::npos);  // TJ kerning (120/1000 em) is not a word gap
    CHECK(t.text.find(L"\u4E2D\u6587") != std::wstring::npos);  // Identity-H + ToUnicode
    CHECK(t.text.find(L"Inside form") != std::wstring::npos);  // form XObject
    CHECK(t.text.find(L"Red(x)") != std::wstring::npos);
    auto hits = FindText(t, L"hello  world");
    CHECK(hits.size() == 1);
    if (hits.size() == 1) {
      const TextGlyph& g = t.glyphs[hits[0].first];
      CHECK(std::fabs(g.x0 - 72) < 0.01 && std::fabs(g.baseline - 92) < 0.01 && std::fabs(g.size - 12) < 0.01);
      // "Hello World" in Helvetica: 5.8 em... width = sum of AFM widths * 12 / 1000
      const TextGlyph& e = t.glyphs[hits[0].second];
      double w = 0;
      for (wchar_t c : std::wstring(L"Hello World")) w += StdFontWidth("Helvetica", c);
      CHECK(std::fabs(e.x1 - (72 + w * 12 / 1000)) < 0.05);
      CHECK(RangeText(t, hits[0].first, hits[0].second) == L"Hello World");
      CHECK(RangeRects(t, hits[0].first, hits[0].second).size() == 1);
    }
    CHECK(FindText(t, L"HELLO", true).empty() && FindText(t, L"wor", false, true).empty() && FindText(t, L"world", false, true).size() == 1);
    auto zh = FindText(t, L"\u4E2D\u6587");
    CHECK(zh.size() == 1 && zh.size() == 1 && std::fabs(t.glyphs[zh[0].second].x1 - 120) < 0.01);  // 2 glyphs of 500/1000 * 20 pt
    int r = RunAt(t, 80, 88);
    CHECK(r >= 0 && t.runs[r].font == "Helvetica" && std::fabs(t.runs[r].size - 12) < 0.01);
    int rr = RunAt(t, 305, 88);
    CHECK(rr >= 0 && t.runs[rr].color == 0xFF0000);
    int zr = zh.size() ? t.glyphs[zh[0].first].run : -1;
    CHECK(zr >= 0 && t.runs[zr].font == "SimSun");
    CHECK(GlyphAt(t, 75, 88, false) == hits[0].first);
  }
  // ---- edit text: remove a run from the content, following text keeps its position
  if (d.pages.size() == 1) {
    PageText t = ExtractText(d, d.pages[0]);
    auto l = FindText(t, L"Left"), r = FindText(t, L"Right");
    CHECK(l.size() == 1 && r.size() == 1);
    if (l.size() == 1 && r.size() == 1) {
      float rx = t.glyphs[r[0].first].x0;
      int lr = t.glyphs[l[0].first].run;
      CHECK(t.glyphs[r[0].first].run != lr && t.runs[t.glyphs[r[0].first].run].color == 0x0000FF);
      Page pg = d.pages[0];
      CHECK(RemoveRuns(d, pg, t, {lr}));
      PageText t2 = ExtractText(d, pg);
      auto r2 = FindText(t2, L"Right");
      CHECK(FindText(t2, L"Left").empty() && r2.size() == 1 && t2.text.find(L"Hello World") != std::wstring::npos);
      CHECK(r2.size() == 1 && std::fabs(t2.glyphs[r2[0].first].x0 - rx) < 0.01);
      int hw = FindText(t2, L"Hello World").size() ? t2.glyphs[FindText(t2, L"Hello World")[0].first].run : -1;
      Page pg2 = pg;
      CHECK(hw >= 0 && RemoveRuns(d, pg2, t2, {hw}));
      PageText t3 = ExtractText(d, pg2);
      auto s3 = FindText(t3, L"Second");
      CHECK(t3.text.find(L"Hello") == std::wstring::npos && s3.size() == 1 && std::fabs(t3.glyphs[s3[0].first].x0 - 72) < 0.01 && std::fabs(t3.glyphs[s3[0].first].baseline - 112) < 0.01);
      int form = FindText(t3, L"Inside form").size() ? t3.glyphs[FindText(t3, L"Inside form")[0].first].run : -1;
      Page pg3 = pg2;
      CHECK(form >= 0 && !RemoveRuns(d, pg3, t3, {form}) && pg3.dict == pg2.dict);  // form XObject text: not rewritten
    }
  }
  // ---- outline and info
  auto ol = d.Outline();
  CHECK(ol.size() == 2);
  if (ol.size() == 2) {
    CHECK(ol[0].title == L"Chapter 1" && ol[0].pageNum == 3 && ol[0].top == 700);
    CHECK(ol[1].title == L"\u7B2C\u4E8C\u7AE0" && ol[1].pageNum == 3 && ol[1].top == 300);
  }
  CHECK(d.InfoText("Title") == L"Old title");
  // ---- overrides (undo support)
  {
    auto before = d.Overrides();
    P nd = MakeDict();
    nd->Set("Title", MakeStr("x"));
    d.SetObj(14, nd);
    int added = d.AddObj(MakeInt(5));
    CHECK(d.InfoText("Title") == L"x" && d.GetObj(added)->n == 5);
    auto after = d.Overrides();
    d.RestoreOverrides(before);
    CHECK(d.InfoText("Title") == L"Old title");
    d.RestoreOverrides(after);
    CHECK(d.InfoText("Title") == L"x");
    d.RestoreOverrides(before);
  }
  // ---- save: info, encryption (all methods), compression
  for (int mode = 0; mode < 4; mode++) {
    const char* methods[] = {"", "aes256", "aes128", "rc4"};
    for (int compress = 0; compress < 2; compress++) {
      Security sec;
      SaveOptions so;
      so.compress = compress != 0;
      so.setInfo = true;
      so.info = {{"Title", L"New \u6807\u9898"}, {"Author", L""}};
      if (mode) { sec.Create(methods[mode], "pw", "", RandomBytes(16)); so.security = &sec; }
      std::string out;
      CHECK(d.Save(out, d.pages, so));
      Document e;
      if (mode) {
        CHECK(!e.Load(out) && e.needPassword && e.encrypted);
        Document f;
        CHECK(!f.Load(out, nullptr, "bad"));
      }
      Document g;
      CHECK(g.Load(out, nullptr, mode ? "pw" : ""));
      CHECK(g.pages.size() == 1 && g.InfoText("Title") == L"New \u6807\u9898" && g.InfoText("Author").empty());
      CHECK(!mode || out.find("Hello World") == std::string::npos);
      if (g.pages.size() == 1) {
        PageText t = ExtractText(g, g.pages[0]);
        CHECK(t.text.find(L"Hello World") != std::wstring::npos && t.text.find(L"\u4E2D\u6587") != std::wstring::npos);
      }
      CHECK(g.Outline().size() == 2);
      CHECK(compress == 0 || out.find("/ObjStm") != std::string::npos);
      // re-save the decrypted document unencrypted
      std::string plain;
      CHECK(g.Save(plain) && (compress || plain.find("Hello World") != std::string::npos));
    }
  }
  return fail;
}

int PdfUnitTests(int& pass, int& fail) {
  for (int broken = 0; broken < 2; broken++) {
    Document d;
    CHECK(d.Load(MiniPdf(broken != 0)));
    CHECK(d.repaired == (broken != 0));
    CHECK(d.pages.size() == 2);
    if (d.pages.size() != 2) continue;
    CHECK(d.Rotation(d.pages[0]) == 90);  // inherited from the page tree
    double w, h;
    d.DisplaySize(d.pages[0], w, h);
    CHECK(w == 300 && h == 200);
    Box b = d.PageBox(d.pages[1]);
    CHECK(b.x0 == 10 && b.W() == 100 && b.H() == 200);
    P info = d.pages[1].dict->Get("Info");
    CHECK(info && info->s == "a(b)cA");
    P hx = d.pages[1].dict->Get("H");
    CHECK(hx && hx->s == "He`" && hx->hex);
    P nm = d.pages[1].dict->Get("N");
    CHECK(nm && nm->s == "A B");
    // edit, save, reload
    d.Rotate(d.pages[1], -90);
    d.AppendContent(d.pages[0], "1 0 0 RG 0 0 m 10 10 l S\n", {{"ExtGState", {"G1", MakeDict()}}});
    std::vector<Page> list = {d.pages[1], d.pages[0], d.MakeBlank(100, 50)};
    std::string out;
    CHECK(d.Save(out, list));
    Document e;
    CHECK(e.Load(out) && !e.repaired);
    CHECK(e.pages.size() == 3);
    if (e.pages.size() == 3) {
      CHECK(e.Rotation(e.pages[0]) == 270);
      P c = e.Resolve(e.pages[1].dict->Get("Contents"));
      CHECK(c && c->t == T::Array && c->a.size() == 3);
      std::string dec;
      CHECK(c && c->a.size() == 3 && e.Decode(e.Resolve(c->a[2]), dec) && dec.find("10 10 l") != std::string::npos);
      P res = e.Resolve(e.pages[1].dict->Get("Resources"));
      CHECK(res && e.Resolve(res->Get("ExtGState")) && e.Resolve(res->Get("ExtGState"))->Get("G1"));
      CHECK(e.PageBox(e.pages[2]).W() == 100);
      P s2 = e.pages[0].dict->Get("Info");
      CHECK(s2 && s2->s == "a(b)cA");
    }
  }
  CHECK(Num(1.0) == "1" && Num(-0.0001) == "0" && Num(2.5) == "2.5" && Num(1.23456, 2) == "1.23");
  CHECK(Serialize(MakeName("A B#")) == "/A#20B#23");
  CHECK(Serialize(MakeStr("x(y)")) == "(x\\(y\\))");
  Document bad;
  CHECK(!bad.Load("hello"));
  PdfFeatureTests(pass, fail);
  return fail;
}
