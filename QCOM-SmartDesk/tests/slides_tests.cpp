// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// Unit tests of the Slides model: PPTX round trip of transitions, animations, tables, notes,
// groups, pictures (crop), gradients, shadows, autofit; kept masters; table styles; rendering.
#include "../src/slides/slides.h"
#include "../src/common/zip.h"
#include "../src/common/gfx.h"
#include <cstdio>
#include <cstring>
#include <string>

#ifndef QCSD_WITH_WRITER  // docx.cpp is linked into the unit tests when the Writer tests are built
namespace qcsd {
// provided by the Writer module in the application
std::string CorePropsXml(const std::wstring&, const std::wstring&) {
  return "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<cp:coreProperties xmlns:cp=\"http://schemas.openxmlformats.org/package/2006/metadata/core-properties\"/>";
}
std::string AppPropsXml(const char*) {
  return "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<Properties xmlns=\"http://schemas.openxmlformats.org/officeDocument/2006/extended-properties\"/>";
}
}  // namespace qcsd
#endif

using namespace qcsd;
using namespace qcsd::sl;

namespace {

TextPara Para(const wchar_t* t) {
  TextPara p;
  TextRun r;
  r.text = t;
  p.runs.push_back(r);
  return p;
}

bytes TinyPng() {
  GdiplusStartupOnce();
  Gdiplus::Bitmap b(40, 20, PixelFormat32bppARGB);
  {
    Gdiplus::Graphics g(&b);
    g.Clear(Gdiplus::Color(255, 200, 30, 30));
  }
  bytes out;
  EncodeImage(&b, L"image/png", out);
  return out;
}

// renders a slide into a 32 bpp DIB and returns the pixel colour at (x, y) of a w x h bitmap
COLORREF Pixel(const Deck& d, const Slide& s, int w, int h, int x, int y) {
  BITMAPINFO bi = {};
  bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
  bi.bmiHeader.biWidth = w;
  bi.bmiHeader.biHeight = -h;
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  void* bits = nullptr;
  HBITMAP bmp = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  HDC dc = CreateCompatibleDC(nullptr);
  HGDIOBJ old = SelectObject(dc, bmp);
  RECT r = {0, 0, w, h};
  RenderSlide(dc, d, s, r, false);
  GdiFlush();
  uint32_t v = ((uint32_t*)bits)[y * w + x];
  SelectObject(dc, old);
  DeleteDC(dc);
  DeleteObject(bmp);
  return RGB((v >> 16) & 255, (v >> 8) & 255, v & 255);
}

bool Near(COLORREF a, COLORREF b, int tol = 10) {
  return abs(GetRValue(a) - GetRValue(b)) <= tol && abs(GetGValue(a) - GetGValue(b)) <= tol && abs(GetBValue(a) - GetBValue(b)) <= tol;
}

const Shape* ById(const Slide& s, int id) {
  for (auto& sh : s.shapes) if (sh.id == id) return &sh;
  return nullptr;
}

}  // namespace

int SlidesUnitTests(int& pass, int& fail) {
  auto check = [&](bool c, const char* what) { if (c) pass++; else { fail++; printf("FAIL slides: %s\n", what); } };
  GdiplusStartupOnce();
  // ---- presets
  {
    bool ok = true;
    for (int k = (int)Kind::Rect; k <= (int)Kind::Cloud; k++) {
      Kind kk = (Kind)k;
      if (kk == Kind::Picture) continue;
      if (PresetKind(PresetName(kk)) != kk) ok = false;
    }
    check(ok, "preset names round trip");
    check(PresetKind("flowChartDecision") == Kind::Diamond && PresetKind("unknownShape") == Kind::Rect, "preset fallbacks");
  }
  // ---- build a deck
  Deck d;
  d.slides.reserve(3);  // s2 below refers into the vector
  d.slides.push_back(MakeSlide(d, 0));
  d.slides[0].shapes[0].paras = {Para(L"Title \u6807\u9898")};
  d.slides[0].trans = {TR_PUSH, 1, 1250, true, -1};
  d.slides[0].notes = L"First line\r\nSecond line";
  d.slides.push_back(MakeSlide(d, 2));
  Slide& s2 = d.slides[1];
  s2.trans = {TR_SPLIT, 3, 0, false, 4000};
  s2.bg = RGB(250, 240, 200);
  s2.bg2 = RGB(200, 100, 50);
  Shape star;
  star.kind = Kind::Star5;
  star.x = 914400; star.y = 914400; star.cx = 1828800; star.cy = 1828800;
  star.fill = RGB(255, 0, 0); star.fill2 = RGB(0, 0, 255); star.gradAng = 2700000;
  star.shadow = true; star.rot = 1800000; star.flipH = true;
  star.adj = {{"adj", 25000}, {"hf", 105146}, {"vf", 110557}};
  star.paras = {Para(L"Star")};
  star.id = 5; star.name = L"Star";
  s2.shapes.push_back(star);
  Shape pic;
  pic.kind = Kind::Picture;
  pic.image = TinyPng();
  pic.imageExt = "png";
  pic.x = 4000000; pic.y = 1000000; pic.cx = 2000000; pic.cy = 1000000;
  pic.crop[0] = 10000; pic.crop[2] = 5000;
  pic.id = 6; pic.name = L"Pic";
  s2.shapes.push_back(pic);
  Shape g;
  g.kind = Kind::Group;
  g.id = 7;
  g.name = L"Grp";
  Shape a, b;
  a.kind = Kind::Ellipse; a.x = 100000; a.y = 4000000; a.cx = 500000; a.cy = 500000; a.fill = RGB(0, 128, 0); a.id = 8;
  b = a; b.x = 800000; b.id = 9; b.kind = Kind::Hexagon;
  g.kids = {a, b};
  g.x = 100000; g.y = 4000000; g.cx = 1200000; g.cy = 500000;
  s2.shapes.push_back(g);
  Shape tb = MakeTable(d, 3, 4);
  tb.id = 10;
  tb.table.cells[0][0].paras = {Para(L"H1")};
  tb.table.cells[2][3].paras = {Para(L"Last")};
  tb.table.cells[1][0].gridSpan = 2;
  tb.table.cells[1][1].hMerge = true;
  tb.table.cells[2][2].fill = RGB(1, 2, 3);
  tb.table.cells[2][2].bL = RGB(9, 9, 9);
  tb.table.cells[2][2].bB = -1;
  tb.table.firstCol = true;
  tb.table.bandRow = false;
  tb.table.styleId = TableStyles()[3].id;
  tb.y = 5000000;
  s2.shapes.push_back(tb);
  Shape txt;
  txt.kind = Kind::Text;
  txt.x = 6000000; txt.y = 3000000; txt.cx = 2000000; txt.cy = 300000;
  txt.autofit = 2;
  txt.paras = {Para(L"one"), Para(L"two"), Para(L"three")};
  txt.id = 11;
  s2.shapes.push_back(txt);
  s2.anims = {
      {5, AE_FLY, false, 8, 750, 0, AT_CLICK},
      {6, AE_FADE, false, 4, 500, 250, AT_WITH},
      {7, AE_ZOOM, false, 4, 600, 0, AT_AFTER},
      {10, AE_WIPE, false, 1, 400, 0, AT_CLICK},
      {5, AE_APPEAR, true, 4, 0, 0, AT_CLICK},
      {11, AE_FADE, true, 4, 300, 0, AT_AFTER},
  };
  d.slides.push_back(MakeSlide(d, 1));
  d.slides[2].hidden = true;
  d.slides[2].hideMaster = true;
  d.slides[2].anims = {{2, AE_FADE, false, 4, 500, 0, AT_AFTER}};  // automatic start
  // ---- autofit
  {
    Shape t = txt;
    AutoFit(d, t);
    check(t.cy > 600000, "autofit resizes the shape to the text");
    Shape s = txt;
    s.autofit = 1;
    s.cy = 300000;
    AutoFit(d, s);
    check(s.fontScale < 0.9 && s.fontScale >= 0.25, "autofit shrinks the text");
    Shape tt = tb;
    tt.table.cells[0][1].paras = {Para(L"a"), Para(L"b"), Para(L"c"), Para(L"d")};
    long long before = tt.table.rows[0];
    AutoFit(d, tt);
    check(tt.table.rows[0] > before && tt.cy > tb.cy, "table rows grow to fit the text");
  }
  AutoFit(d, s2.shapes.back());
  // ---- write + read
  bytes file = WritePptx(d);
  Deck r;
  std::wstring err;
  check(ReadPptx(file, r, &err), "read back");
  check(r.slides.size() == 3, "slide count");
  if (r.slides.size() == 3) {
    const Slide& r1 = r.slides[0];
    const Slide& r2 = r.slides[1];
    const Slide& r3 = r.slides[2];
    check(r1.trans.type == TR_PUSH && r1.trans.dir == 1 && r1.trans.dur == 1250 && r1.trans.advClick, "push transition");
    check(r2.trans.type == TR_SPLIT && r2.trans.dir == 3 && !r2.trans.advClick && r2.trans.advAfter == 4000, "split transition + timing");
    check(r1.notes == L"First line\r\nSecond line", "notes");
    check(r1.shapes.size() >= 1 && r1.shapes[0].phType == 3 && r1.shapes[0].paras[0].PlainText() == L"Title \u6807\u9898", "title placeholder");
    check(r3.hidden && r3.hideMaster, "hidden slide / hide background graphics");
    check(r2.bg == (int)RGB(250, 240, 200) && r2.bg2 == (int)RGB(200, 100, 50), "gradient background");
    const Shape* st = ById(r2, 5);
    check(st && st->kind == Kind::Star5 && st->fill == (int)RGB(255, 0, 0) && st->fill2 == (int)RGB(0, 0, 255) && st->gradAng == 2700000, "star gradient");
    check(st && st->shadow && st->rot == 1800000 && st->flipH, "shadow / rotation / flip");
    check(st && st->adj.size() == 3 && st->adj[0].first == "adj" && st->adj[0].second == 25000, "adjust values");
    const Shape* pc = ById(r2, 6);
    check(pc && pc->kind == Kind::Picture && pc->crop[0] == 10000 && pc->crop[2] == 5000 && pc->crop[1] == 0, "picture crop");
    check(pc && pc->image.size() > 20, "picture data");
    const Shape* gr = ById(r2, 7);
    check(gr && gr->kind == Kind::Group && gr->kids.size() == 2 && gr->kids[1].kind == Kind::Hexagon && gr->kids[1].x == 800000, "group");
    const Shape* t = ById(r2, 10);
    check(t && t->kind == Kind::Table && t->table.Rows() == 3 && t->table.Cols() == 4, "table size");
    if (t && t->table.Rows() == 3) {
      check(t->table.cells[0][0].PlainText() == L"H1" && t->table.cells[2][3].PlainText() == L"Last", "table text");
      check(t->table.cells[1][0].gridSpan == 2 && t->table.cells[1][1].hMerge, "table merge");
      check(t->table.cells[2][2].fill == (int)RGB(1, 2, 3) && t->table.cells[2][2].bL == (int)RGB(9, 9, 9) && t->table.cells[2][2].bB == -1 && t->table.cells[2][2].bT == -2, "cell fill / borders");
      check(t->table.firstCol && !t->table.bandRow && t->table.firstRow && t->table.styleId == TableStyles()[3].id, "table style options");
    }
    const Shape* tx = ById(r2, 11);
    check(tx && tx->autofit == 2, "autofit flag");
    check(r2.anims.size() == 6, "animation count");
    if (r2.anims.size() == 6) {
      bool same = true;
      for (size_t i = 0; i < 6; i++) {
        const Anim &x = s2.anims[i], &y = r2.anims[i];
        if (x.spid != y.spid || x.effect != y.effect || x.exit != y.exit || x.trigger != y.trigger || x.delay != y.delay) same = false;
        if (x.effect != AE_APPEAR && x.dur != y.dur) same = false;
        if ((x.effect == AE_FLY || x.effect == AE_WIPE) && x.dir != y.dir) same = false;
      }
      check(same, "animations (effect, direction, trigger, duration, delay)");
    }
    check(r3.anims.size() == 1 && r3.anims[0].trigger == AT_AFTER, "auto-start animation");
    check(r.keep && r.keep->count("ppt/slideMasters/slideMaster1.xml") && r.layouts.size() == 4, "default master + layouts written and kept");
    check(r1.layout >= 0 && r.layouts[r1.layout].type == "title" && r.layouts[r2.layout].type == "blank", "slide layouts");
    // second round trip is stable
    bytes again = WritePptx(r);
    Deck r2d;
    check(ReadPptx(again, r2d, &err) && r2d.slides.size() == 3 && r2d.slides[1].anims.size() == 6 && r2d.layouts.size() == 4, "second round trip");
    ZipReader z1, z2;
    bytes third = WritePptx(r2d);
    check(z1.Open(again) && z2.Open(third) && z1.ReadText("ppt/slides/slide2.xml") == z2.ReadText("ppt/slides/slide2.xml"), "slide xml is idempotent");
    check(z2.ReadText("ppt/slideMasters/slideMaster1.xml") == z1.ReadText("ppt/slideMasters/slideMaster1.xml"), "master kept verbatim");
    check(z2.Has("ppt/notesSlides/notesSlide1.xml") && z2.Has("ppt/notesMasters/notesMaster1.xml") && !z2.Has("ppt/notesSlides/notesSlide2.xml"), "notes parts");
    std::string ct = z2.ReadText("[Content_Types].xml");
    check(ct.find("notesSlide1.xml") != std::string::npos && ct.find("slideLayout4.xml") != std::string::npos, "content types");
    std::string sx = z2.ReadText("ppt/slides/slide1.xml");
    check(sx.find("p14:dur=\"1250\"") != std::string::npos && sx.find("<p:push dir=\"u\"/>") != std::string::npos, "transition xml");
    std::string s2x = z2.ReadText("ppt/slides/slide2.xml");
    check(s2x.find("<p:bldP spid=\"5\" grpId=\"1\"") != std::string::npos && s2x.find("nodeType=\"withEffect\"") != std::string::npos, "build list per effect");
  }
  // ---- colour scheme
  {
    Deck c = d;
    COLORREF oldAcc = c.scheme[4];
    c.slides[1].shapes[0].fill = (int)oldAcc;
    const SchemeInfo& green = ColorSchemes()[3];
    ApplyColorScheme(c, std::vector<COLORREF>(green.c, green.c + 12), green.en);
    check(c.scheme[4] == green.c[4] && c.slides[1].shapes[0].fill == (int)green.c[4], "theme colours remap accents");
    Deck rr;
    check(ReadPptx(WritePptx(c), rr, &err) && rr.scheme[4] == green.c[4], "theme colours saved");
  }
  // ---- table style look
  {
    Shape t = MakeTable(d, 3, 2);
    CellLook h = TableCellLook(d, t.table, 0, 0), b1 = TableCellLook(d, t.table, 1, 0), b2 = TableCellLook(d, t.table, 2, 0);
    check(h.fill == (int)d.scheme[4] && h.bold && h.text == (int)d.scheme[1], "header row look");
    check(b1.fill != b2.fill && b1.fill >= 0 && !b1.bold, "banded rows look");
    t.table.styleId = TableStyles()[7].id;  // grid
    CellLook gl = TableCellLook(d, t.table, 1, 1);
    check(gl.fill < 0 && gl.border[0] == (int)d.scheme[0], "table grid style");
  }
  // ---- rendering
  {
    Deck rd;
    Slide s;
    Shape rc;
    rc.kind = Kind::Rect;
    rc.x = 0; rc.y = 0; rc.cx = rd.cx / 2; rc.cy = rd.cy;
    rc.fill = RGB(255, 0, 0); rc.fill2 = RGB(0, 0, 255); rc.gradAng = 0;
    s.shapes.push_back(rc);
    Shape t = MakeTable(rd, 2, 2);
    t.x = rd.cx / 2 + 100000; t.y = 0;
    s.shapes.push_back(t);
    COLORREF l = Pixel(rd, s, 320, 180, 3, 90), r2 = Pixel(rd, s, 320, 180, 156, 90);
    check(GetRValue(l) > 200 && GetBValue(l) < 60 && GetBValue(r2) > 200 && GetRValue(r2) < 60, "gradient rendering");
    COLORREF hdr = Pixel(rd, s, 320, 180, 200, 5);
    check(Near(hdr, rd.scheme[4], 16), "table header rendering");
    Slide e;
    Shape st;
    st.kind = Kind::Star5;
    st.x = rd.cx / 4; st.y = rd.cy / 4; st.cx = rd.cx / 2; st.cy = rd.cy / 2;
    st.fill = RGB(0, 160, 0);
    e.shapes.push_back(st);
    check(Near(Pixel(rd, e, 320, 180, 160, 90), RGB(0, 160, 0)) && Near(Pixel(rd, e, 320, 180, 82, 47), RGB(255, 255, 255)), "star rendering");
    // master decoration is drawn under the slide
    Deck md = rd;
    Layout L;
    L.part = "x";
    L.base.bg = RGB(10, 20, 30);
    Shape band;
    band.kind = Kind::Rect; band.cx = rd.cx; band.cy = rd.cy / 10; band.fill = RGB(200, 0, 200);
    L.base.shapes.push_back(band);
    md.layouts.push_back(L);
    Slide ms;
    ms.layout = 0;
    check(Near(Pixel(md, ms, 320, 180, 160, 5), RGB(200, 0, 200)) && Near(Pixel(md, ms, 320, 180, 160, 120), RGB(10, 20, 30)), "layout decoration + background");
    ms.hideMaster = true;
    check(Near(Pixel(md, ms, 320, 180, 160, 5), RGB(10, 20, 30)), "hide background graphics");
  }
  return fail;
}
