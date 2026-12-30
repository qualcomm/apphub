// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// Unit tests for the container / XML / formula / PDF code. Built by tests\run_tests.ps1.
#include "../src/common/zip.h"
#include "../src/common/xml.h"
#include "../src/common/util.h"
#include <cstdio>
#include <cstdlib>
#include <string>

static int g_fail = 0, g_pass = 0;
#define CHECK(c) do { if (c) g_pass++; else { g_fail++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

#ifdef QCSD_WITH_SHEET
int SheetUnitTests(int& pass, int& fail);
#endif
#ifdef QCSD_WITH_PDF
int PdfUnitTests(int& pass, int& fail);
#endif
#ifdef QCSD_WITH_LEGACY
int LegacyUnitTests(int& pass, int& fail);
#endif
#ifdef QCSD_WITH_WRITER
int WriterUnitTests(int& pass, int& fail);
#endif
#ifdef QCSD_WITH_SLIDES
int SlidesUnitTests(int& pass, int& fail);
#endif

int main(int argc, char** argv) {
  using namespace qcsd;
  if (argc > 1) {  // diagnostic: dump a package
    bytes data;
    if (!ReadFileBytes(U16(argv[1]), data)) { printf("cannot read\n"); return 2; }
    ZipReader z;
    printf("open=%d\n", z.Open(data));
    for (auto& n : z.Names()) {
      std::vector<uint8_t> b;
      bool ok = z.Read(n, b);
      XmlNode x;
      bool px = n.size() > 4 && (n.substr(n.size() - 4) == ".xml" || n.substr(n.size() - 5) == ".rels") ? ParseXml(std::string(b.begin(), b.end()), x) : false;
      printf("%-40s read=%d size=%d xml=%d root=%s children=%d\n", n.c_str(), ok, (int)b.size(), px, x.name.c_str(), (int)x.children.size());
    }
    return 0;
  }
  // Deflate/Inflate round trip on several data shapes.
  for (int kind = 0; kind < 4; kind++) {
    std::vector<uint8_t> d;
    srand(kind + 1);
    size_t n = kind == 0 ? 0 : kind == 1 ? 10 : kind == 2 ? 200000 : 70000;
    for (size_t i = 0; i < n; i++) d.push_back(kind == 2 ? (uint8_t)("<w:p><w:r><w:t>hello</w:t></w:r></w:p>"[i % 38]) : (uint8_t)(rand() & 0xFF));
    auto c = Deflate(d.data(), d.size());
    std::vector<uint8_t> back;
    bool ok = Inflate(c.data(), c.size(), back, d.size());
    CHECK(ok);
    CHECK(back == d);
    if (kind == 2) CHECK(c.size() < d.size() / 10);
  }
  // ZIP round trip
  {
    ZipWriter w;
    std::string big(100000, 'x');
    w.Add("a.txt", "hello");
    w.Add("dir/b.xml", big);
    auto z = w.Finish();
    ZipReader r;
    CHECK(r.Open(z));
    CHECK(r.ReadText("a.txt") == "hello");
    CHECK(r.ReadText("DIR/B.XML") == big);
    CHECK(!r.Has("missing"));
  }
  // XML
  {
    XmlNode n;
    CHECK(ParseXml("<?xml version=\"1.0\"?><a:root xmlns:a=\"x\"><a:b v=\"1&amp;2\">t&lt;x&#x4E2D;</a:b><c/><![CDATA[<raw>]]></a:root>", n));
    CHECK(n.is("root"));
    CHECK(n.child("b") && n.child("b")->attr("v") == "1&2");
    CHECK(n.child("b")->text == "t<x\xE4\xB8\xAD");
    CHECK(n.child("c") != nullptr);
    CHECK(n.text == "<raw>");
  }
  CHECK(ResolvePart("word", "../media/x.png") == "media/x.png");
  CHECK(ResolvePart("ppt/slides", "../media/i.png") == "ppt/media/i.png");
#ifdef QCSD_WITH_SHEET
  SheetUnitTests(g_pass, g_fail);
#endif
#ifdef QCSD_WITH_PDF
  PdfUnitTests(g_pass, g_fail);
#endif
#ifdef QCSD_WITH_LEGACY
  LegacyUnitTests(g_pass, g_fail);
#endif
#ifdef QCSD_WITH_WRITER
  WriterUnitTests(g_pass, g_fail);
#endif
#ifdef QCSD_WITH_SLIDES
  SlidesUnitTests(g_pass, g_fail);
#endif
  printf("%d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
