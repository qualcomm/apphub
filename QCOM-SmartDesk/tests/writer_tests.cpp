// Copyright (c) 2026 Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// Writer document-model tests: DOCX headers/footers, fields, TOC, footnotes, comments and
// tracked changes; RTF (RichEdit) round trips of the same constructs. Built by tests\run_tests.ps1.
#include "../src/writer/docmodel.h"
#include "../src/writer/spell.h"
#include <objbase.h>
#include "../src/common/zip.h"
#include "../src/common/xml.h"
#include <cstdio>
#include <string>

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "winspool.lib")
#pragma comment(lib, "ole32.lib")

using namespace qcsd;

static int* g_wp;
static int* g_wf;
#define WCHECK(c) do { if (c) (*g_wp)++; else { (*g_wf)++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

static Para TextPara(const std::wstring& t) {
  Para p;
  Run r;
  r.text = t;
  p.runs.push_back(r);
  return p;
}
static Run TextRun(const std::wstring& t) { Run r; r.text = t; return r; }
static Run LinkRun(const std::wstring& t, const std::wstring& link) { Run r; r.text = t; r.p.link = link; return r; }
static std::wstring BodyText(const Doc& d) {
  std::wstring s;
  for (auto& b : d.blocks) if (!b.table) { for (auto& r : b.para.runs) s += r.text; s += L"|"; }
  return s;
}
static const Run* FindRun(const Doc& d, const std::wstring& text) {
  for (auto& b : d.blocks) if (!b.table) for (auto& r : b.para.runs) if (r.text.find(text) != std::wstring::npos) return &r;
  return nullptr;
}

static Doc SampleDoc() {
  Doc d;
  d.cols = 2;
  d.colSpace = 567;
  d.titlePg = true;
  d.hdrDist = 600;
  {
    Para h = TextPara(L"Page ");
    h.align = 1;
    h.runs.push_back(LinkRun(L"1", L"qcsd:PAGE"));
    h.runs.push_back(TextRun(L" of "));
    h.runs.push_back(LinkRun(L"9", L"qcsd:NUMPAGES"));
    d.header[HF_DEFAULT].push_back(h);
    d.header[HF_FIRST].push_back(TextPara(L"First page header"));
    d.footer[HF_DEFAULT].push_back(TextPara(L"Footer text"));
  }
  Block b;
  b.para = TextPara(L"Contents"); b.para.toc = 10; d.blocks.push_back(b);
  b.para = TextPara(L"Intro\t1"); b.para.toc = 1; d.blocks.push_back(b);
  b.para = TextPara(L"Detail\t2"); b.para.toc = 2; d.blocks.push_back(b);
  b.para = TextPara(L"Intro"); b.para.heading = 1; d.blocks.push_back(b);
  {
    Para p = TextPara(L"Body with note");
    Run fn = LinkRun(L"1", QcsdLinkFn(7));
    fn.p.sup = true;
    p.runs.push_back(fn);
    p.runs.push_back(TextRun(L" and "));
    p.runs.push_back(LinkRun(L"commented words", QcsdLinkCm(3)));
    p.runs.push_back(TextRun(L" end."));
    b.para = p;
    d.blocks.push_back(b);
  }
  {
    Para p = TextPara(L"Tracked: ");
    Run ins = TextRun(L"inserted");
    ins.p.rev = 1; ins.p.revIdx = 1;
    Run del = TextRun(L"deleted");
    del.p.rev = 2; del.p.revIdx = 2;
    p.runs.push_back(ins);
    p.runs.push_back(TextRun(L" "));
    p.runs.push_back(del);
    b.para = p;
    d.blocks.push_back(b);
  }
  {
    Para p = TextPara(L"Point comment");
    p.runs.push_back(LinkRun(std::wstring(1, kCommentMark), QcsdLinkCm(4)));
    b.para = p;
    d.blocks.push_back(b);
  }
  b.para = TextPara(L"Detail"); b.para.heading = 2; d.blocks.push_back(b);
  d.revs = {RevInfo(), {L"Alice", L"2026-01-02T03:04:05Z"}, {L"Bob", L""}};
  Note n; n.id = 7; n.paras.push_back(TextPara(L"The footnote text."));
  d.footnotes.push_back(n);
  Comment c; c.id = 3; c.author = L"Carol"; c.initials = L"C"; c.date = L"2026-02-03T00:00:00Z"; c.paras.push_back(TextPara(L"Range comment"));
  d.comments.push_back(c);
  Comment c2; c2.id = 4; c2.author = L"Dan"; c2.paras.push_back(TextPara(L"Point remark"));
  d.comments.push_back(c2);
  Comment orphan; orphan.id = 9; orphan.paras.push_back(TextPara(L"orphan"));
  d.comments.push_back(orphan);
  d.trackChanges = true;
  return d;
}

static void DocxTests() {
  Doc d = SampleDoc();
  bytes pkg = WriteDocx(d);
  ZipReader z;
  WCHECK(z.Open(pkg));
  std::string doc = z.ReadText("word/document.xml");
  XmlNode x;
  WCHECK(ParseXml(doc, x));
  WCHECK(doc.find("TOC \\o \"1-3\" \\h \\z \\u") != std::string::npos);
  WCHECK(doc.find("docPartGallery w:val=\"Table of Contents\"") != std::string::npos);
  WCHECK(doc.find("<w:footnoteReference w:id=\"7\"/>") != std::string::npos);
  WCHECK(doc.find("<w:commentRangeStart w:id=\"3\"/>") != std::string::npos);
  WCHECK(doc.find("<w:commentRangeEnd w:id=\"3\"/>") != std::string::npos);
  WCHECK(doc.find("<w:commentRangeStart w:id=\"4\"/>") != std::string::npos);
  WCHECK(doc.find("w:author=\"Alice\" w:date=\"2026-01-02T03:04:05Z\"") != std::string::npos);
  WCHECK(doc.find("<w:delText xml:space=\"preserve\">deleted</w:delText>") != std::string::npos);
  WCHECK(doc.find("<w:headerReference w:type=\"first\"") != std::string::npos);
  WCHECK(doc.find("<w:titlePg/>") != std::string::npos);
  WCHECK(doc.find("<w:cols w:num=\"2\" w:space=\"567\"/>") != std::string::npos);
  WCHECK(doc.find(std::string(1, (char)0xE2)) == std::string::npos);  // the comment mark glyph is not written
  std::string hdrs;
  for (auto& n : z.Names()) if (n.find("word/header") == 0 || n.find("word/footer") == 0) hdrs += z.ReadText(n);
  WCHECK(hdrs.find(" PAGE ") != std::string::npos && hdrs.find(" NUMPAGES ") != std::string::npos);
  WCHECK(z.ReadText("word/footnotes.xml").find("The footnote text.") != std::string::npos);
  std::string cm = z.ReadText("word/comments.xml");
  WCHECK(cm.find("Range comment") != std::string::npos && cm.find("w:author=\"Carol\"") != std::string::npos);
  WCHECK(cm.find("orphan") == std::string::npos);  // comments without an anchor are dropped
  WCHECK(z.ReadText("word/settings.xml").find("<w:trackRevisions/>") != std::string::npos);
  WCHECK(z.ReadText("[Content_Types].xml").find("comments+xml") != std::string::npos);

  Doc r;
  std::wstring err;
  WCHECK(ReadDocx(pkg, r, &err));
  WCHECK(r.cols == 2 && r.colSpace == 567);
  WCHECK(r.titlePg && r.hdrDist == 600);
  WCHECK(r.trackChanges);
  WCHECK(ParasText(r.header[HF_FIRST]) == L"First page header");
  WCHECK(ParasText(r.footer[HF_DEFAULT]) == L"Footer text");
  WCHECK(r.header[HF_DEFAULT].size() == 1 && r.header[HF_DEFAULT][0].align == 1);
  bool page = false, num = false;
  for (auto& run : r.header[HF_DEFAULT][0].runs) { page |= run.p.link == L"qcsd:PAGE"; num |= run.p.link == L"qcsd:NUMPAGES"; }
  WCHECK(page && num);
  int tocN = 0, tocH = 0;
  for (auto& b : r.blocks) if (!b.table) { if (b.para.toc >= 1 && b.para.toc <= 9) tocN++; if (b.para.toc == 10) tocH++; }
  WCHECK(tocN == 2 && tocH == 1);
  const Run* fn = nullptr;
  for (auto& b : r.blocks) for (auto& run : b.para.runs) if (QcsdLinkId(run.p.link, L"fn") == 7) fn = &run;
  WCHECK(fn && fn->text == L"1" && fn->p.sup);
  WCHECK(r.FindNote(7) && ParasText(r.FindNote(7)->paras) == L"The footnote text.");
  const Run* cr = FindRun(r, L"commented words");
  WCHECK(cr && QcsdLinkId(cr->p.link, L"cm") == 3);
  WCHECK(r.FindComment(3) && r.FindComment(3)->author == L"Carol" && ParasText(r.FindComment(3)->paras) == L"Range comment");
  const Run* pc = FindRun(r, std::wstring(1, kCommentMark));
  WCHECK(pc && QcsdLinkId(pc->p.link, L"cm") == 4);
  const Run* ins = FindRun(r, L"inserted");
  const Run* del = FindRun(r, L"deleted");
  WCHECK(ins && ins->p.rev == 1 && del && del->p.rev == 2);
  WCHECK(ins && ins->p.revIdx > 0 && ins->p.revIdx < (int)r.revs.size() && r.revs[ins->p.revIdx].author == L"Alice");
  WCHECK(del && del->p.revIdx > 0 && del->p.revIdx < (int)r.revs.size() && r.revs[del->p.revIdx].author == L"Bob");
  int h1 = 0;
  for (auto& b : r.blocks) if (b.para.heading == 1 && b.para.toc == 0) h1++;
  WCHECK(h1 == 1);  // the TOC heading is not a heading
}

// A DOCX-style package written by hand: multi-paragraph comment, fldSimple PAGE, footnote
// with separators, header inherited from an earlier section.
static void WordStyleTests() {
  const char* ns = "xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\"";
  ZipWriter z;
  z.Add("[Content_Types].xml", "<?xml version=\"1.0\"?><Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\"/>");
  z.Add("_rels/.rels", "<?xml version=\"1.0\"?><Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\"><Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"word/document.xml\"/></Relationships>");
  z.Add("word/_rels/document.xml.rels",
        "<?xml version=\"1.0\"?><Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
        "<Relationship Id=\"rId5\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/footer\" Target=\"footer1.xml\"/>"
        "<Relationship Id=\"rId6\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/footnotes\" Target=\"footnotes.xml\"/>"
        "<Relationship Id=\"rId7\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/comments\" Target=\"comments.xml\"/></Relationships>");
  z.Add("word/document.xml", std::string("<?xml version=\"1.0\"?><w:document ") + ns + "><w:body>"
        "<w:p><w:pPr><w:sectPr><w:footerReference w:type=\"default\" r:id=\"rId5\"/></w:sectPr></w:pPr><w:r><w:t>Sec1</w:t></w:r></w:p>"
        "<w:p><w:commentRangeStart w:id=\"0\"/><w:r><w:t>alpha</w:t></w:r></w:p>"
        "<w:p><w:r><w:t>beta</w:t></w:r><w:commentRangeEnd w:id=\"0\"/><w:r><w:commentReference w:id=\"0\"/></w:r><w:r><w:t xml:space=\"preserve\"> gamma</w:t></w:r>"
        "<w:r><w:rPr><w:vertAlign w:val=\"superscript\"/></w:rPr><w:footnoteReference w:id=\"2\"/></w:r></w:p>"
        "<w:p><w:fldSimple w:instr=\" PAGE \"><w:r><w:t>4</w:t></w:r></w:fldSimple><w:r><w:fldChar w:fldCharType=\"begin\"/></w:r><w:r><w:instrText>NUMPAGES</w:instrText></w:r>"
        "<w:r><w:fldChar w:fldCharType=\"separate\"/></w:r><w:r><w:t>8</w:t></w:r><w:r><w:fldChar w:fldCharType=\"end\"/></w:r></w:p>"
        "<w:p><w:del w:id=\"1\" w:author=\"X\"><w:r><w:delText>gone</w:delText></w:r></w:del><w:ins w:id=\"2\" w:author=\"Y\"><w:r><w:t>new</w:t></w:r></w:ins></w:p>"
        "<w:sectPr><w:pgSz w:w=\"12240\" w:h=\"15840\"/></w:sectPr></w:body></w:document>");
  z.Add("word/footer1.xml", std::string("<?xml version=\"1.0\"?><w:ftr ") + ns + "><w:p><w:r><w:t xml:space=\"preserve\">Pg </w:t></w:r><w:r><w:fldChar w:fldCharType=\"begin\"/></w:r><w:r><w:instrText xml:space=\"preserve\"> PAGE \\* MERGEFORMAT </w:instrText></w:r><w:r><w:fldChar w:fldCharType=\"separate\"/></w:r><w:r><w:t>2</w:t></w:r><w:r><w:fldChar w:fldCharType=\"end\"/></w:r></w:p></w:ftr>");
  z.Add("word/footnotes.xml", std::string("<?xml version=\"1.0\"?><w:footnotes ") + ns + "><w:footnote w:type=\"separator\" w:id=\"0\"><w:p><w:r><w:separator/></w:r></w:p></w:footnote>"
        "<w:footnote w:type=\"continuationSeparator\" w:id=\"1\"><w:p><w:r><w:continuationSeparator/></w:r></w:p></w:footnote>"
        "<w:footnote w:id=\"2\"><w:p><w:r><w:footnoteRef/></w:r><w:r><w:t xml:space=\"preserve\"> Note two</w:t></w:r></w:p></w:footnote></w:footnotes>");
  z.Add("word/comments.xml", std::string("<?xml version=\"1.0\"?><w:comments ") + ns + "><w:comment w:id=\"0\" w:author=\"Eve\"><w:p><w:r><w:annotationRef/></w:r><w:r><w:t>Spans</w:t></w:r></w:p></w:comment></w:comments>");
  Doc d;
  WCHECK(ReadDocx(z.Finish(), d, nullptr));
  WCHECK(ParasText(d.footer[HF_DEFAULT]) == L"Pg 2");
  WCHECK(!d.footer[HF_DEFAULT].empty() && d.footer[HF_DEFAULT][0].runs.size() == 2 && d.footer[HF_DEFAULT][0].runs[1].p.link == L"qcsd:PAGE");
  const Run* a = FindRun(d, L"alpha");
  const Run* b = FindRun(d, L"beta");
  const Run* g = FindRun(d, L" gamma");
  WCHECK(a && QcsdLinkId(a->p.link, L"cm") == 0);
  WCHECK(b && QcsdLinkId(b->p.link, L"cm") == 0);
  WCHECK(g && g->p.link.empty());
  WCHECK(d.footnotes.size() == 1 && d.footnotes[0].id == 2 && ParasText(d.footnotes[0].paras) == L"Note two");
  WCHECK(d.comments.size() == 1 && d.comments[0].author == L"Eve" && ParasText(d.comments[0].paras) == L"Spans");
  const Run* p4 = FindRun(d, L"4");
  const Run* p8 = FindRun(d, L"8");
  WCHECK(p4 && p4->p.link == L"qcsd:PAGE");
  WCHECK(p8 && p8->p.link == L"qcsd:NUMPAGES");
  const Run* gone = FindRun(d, L"gone");
  WCHECK(gone && gone->p.rev == 2 && d.revs[gone->p.revIdx].author == L"X");
  WCHECK(d.pageW == 12240);
  // write again: the multi-paragraph comment keeps one range
  bytes again = WriteDocx(d);
  ZipReader z2;
  WCHECK(z2.Open(again));
  std::string doc = z2.ReadText("word/document.xml");
  size_t s1 = doc.find("<w:commentRangeStart w:id=\"0\"/>"), e1 = doc.find("<w:commentRangeEnd w:id=\"0\"/>");
  WCHECK(s1 != std::string::npos && e1 != std::string::npos && s1 < doc.find("alpha") && e1 > doc.find("beta"));
  WCHECK(doc.find("<w:commentRangeStart w:id=\"0\"/>", s1 + 1) == std::string::npos);
}

static void RtfTests() {
  Doc d = SampleDoc();
  std::string rtf = DocToRtf(d);
  WCHECK(rtf.find("HYPERLINK \"qcsd:fn:7\"") != std::string::npos);
  WCHECK(rtf.find("\\revised\\animtext1") != std::string::npos);
  WCHECK(rtf.find("\\deleted\\animtext2") != std::string::npos);
  WCHECK(rtf.find("\\tldot") != std::string::npos);
  Doc r;
  WCHECK(RtfToDoc(rtf, r));
  const Run* fn = nullptr;
  for (auto& b : r.blocks) for (auto& run : b.para.runs) if (QcsdLinkId(run.p.link, L"fn") == 7) fn = &run;
  WCHECK(fn && fn->text == L"1" && fn->p.sup && fn->p.color == -1);
  const Run* cr = FindRun(r, L"commented words");
  WCHECK(cr && QcsdLinkId(cr->p.link, L"cm") == 3 && cr->p.highlight == -1);
  const Run* ins = FindRun(r, L"inserted");
  const Run* del = FindRun(r, L"deleted");
  WCHECK(ins && ins->p.rev == 1 && ins->p.revIdx == 1);
  WCHECK(del && del->p.rev == 2 && del->p.revIdx == 2);
  int toc1 = 0, toc2 = 0, toc10 = 0, heads = 0;
  for (auto& b : r.blocks) {
    if (b.para.toc == 1) toc1++;
    if (b.para.toc == 2) toc2++;
    if (b.para.toc == 10) toc10++;
    if (b.para.heading) heads++;
    if (b.para.toc) { WCHECK(b.para.before % 20 == 0 && b.para.after % 20 == 0); }
  }
  WCHECK(toc1 == 1 && toc2 == 1 && toc10 == 1 && heads == 2);
  // RichEdit's own output style for links (double braces, explicit colour) and revisions
  std::string re = "{\\rtf1\\ansi\\deff0{\\fonttbl{\\f0\\fnil Calibri;}}{\\colortbl ;\\red0\\green0\\blue1;}\n"
                   "\\pard\\f0\\fs24 Ab{{\\field{\\*\\fldinst{HYPERLINK \"qcsd:fn:3\"}}{\\fldrslt{\\cf1\\super 3}}}}\\f0\\fs24 Cd\\animtext3 \\cf1\\revised XY\\cf0\\revised0\\deleted ZZ\\deleted0\\animtext0  end\\par\n}";
  Doc q;
  WCHECK(RtfToDoc(re, q));
  WCHECK(BodyText(q) == L"Ab3CdXYZZ end|");
  const Run* f3 = FindRun(q, L"3");
  WCHECK(f3 && f3->p.link == L"qcsd:fn:3" && f3->p.sup && f3->p.color == -1);
  const Run* xy = FindRun(q, L"XY");
  WCHECK(xy && xy->p.rev == 1 && xy->p.revIdx == 3 && xy->p.color == -1);
  const Run* zz = FindRun(q, L"ZZ");
  WCHECK(zz && zz->p.rev == 2 && zz->p.revIdx == 3);
  const Run* en = FindRun(q, L" end");
  WCHECK(en && en->p.rev == 0 && en->p.link.empty());
  // header RTF with substituted page numbers
  std::string hr = ParasToRtf(d, d.header[HF_DEFAULT], 3, 12);
  WCHECK(hr.find("Page ") != std::string::npos && hr.find("3") != std::string::npos && hr.find("12") != std::string::npos && hr.find("HYPERLINK") == std::string::npos);
  WCHECK(StripLinkInstructions(L"AbHYPERLINK \"qcsd:fn:3\"3Cd") == L"Ab3Cd");
  // revision state rewriting of RichEdit selection RTF
  {
    std::string sel = "{\\rtf1\\ansi{\\fonttbl{\\f0 Calibri;}}\n\\pard\\f0 a\\deleted\\animtext3 b\\deleted0\\animtext0 c\\revised d\\par\n}";
    Doc dd;
    WCHECK(RtfToDoc(RtfSetRevision(sel, 2, 5), dd));
    bool allDel = !dd.blocks.empty();
    std::wstring txt;
    for (auto& run : dd.blocks[0].para.runs) { txt += run.text; allDel = allDel && run.p.rev == 2 && run.p.revIdx == 5; }
    WCHECK(allDel && txt == L"abcd");
    std::string clr = RtfSetRevision(sel, 0, 0);
    WCHECK(clr.find("\\revised0\\deleted0\\animtext0 \\pard") != std::string::npos);
    Doc dc;
    WCHECK(RtfToDoc(clr, dc));
    bool none = !dc.blocks.empty();
    for (auto& run : dc.blocks[0].para.runs) none = none && run.p.rev == 0;
    WCHECK(none);
    Para lp;
    lp.align = 1;
    lp.runs.push_back(LinkRun(L"word", QcsdLinkCm(2)));
    // export RTF for other applications
    {
      Doc sd = SampleDoc();
      std::string ex = RtfForExport(DocToRtf(sd), sd);
      WCHECK(ex.find("qcsd:") == std::string::npos);
      WCHECK(ex.find("{\\footnote") != std::string::npos && ex.find("The footnote text.") != std::string::npos && ex.find("\\ftnbj") != std::string::npos);
      WCHECK(ex.find("{\\header ") != std::string::npos && ex.find("\\fldinst PAGE}") != std::string::npos && ex.find("\\titlepg") != std::string::npos);
      WCHECK(ex.find("commented words") != std::string::npos && ex.find("\\cols2") != std::string::npos);
    }
    std::string frag = RunsToRtf(Doc(), lp);
    WCHECK(frag.find("\\pard") == std::string::npos && frag.find("HYPERLINK \"qcsd:cm:2\"") != std::string::npos && frag.find("\\qc") == std::string::npos);
  }
  WCHECK(StripLinkInstructions(L"plain") == L"plain");
  // footnote renumbering follows body order
  Doc n;
  Block b1; b1.para.runs.push_back(LinkRun(L"9", QcsdLinkFn(20)));
  Block b2; b2.para.runs.push_back(LinkRun(L"9", QcsdLinkFn(5)));
  n.blocks = {b1, b2};
  RenumberFootnotes(n);
  WCHECK(n.blocks[0].para.runs[0].text == L"1" && n.blocks[1].para.runs[0].text == L"2");
  WCHECK(FootnoteOrder(n).size() == 2 && FootnoteOrder(n)[0] == 20);
}

// Windows spell checker wrapper (skipped when the platform has no checker).
static void SpellTests() {
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  {
    Speller sp;
    if (!sp.Ready()) { printf("note: Windows spell checker unavailable, spell tests skipped\n"); return; }
    auto errs = sp.Errors(L"This is a wrod in a sentense.");
    WCHECK(errs.size() == 2 && errs[0].first == 10 && errs[0].second == 4);
    WCHECK(!sp.IsWrong(L"sentence") && sp.IsWrong(L"sentense"));
    auto sug = sp.Suggest(L"wrod");
    bool word = false;
    for (auto& s : sug) word |= s == L"word";
    WCHECK(word);
    sp.Ignore(L"qcomsmartdeskword");
    WCHECK(!sp.IsWrong(L"qcomsmartdeskword"));
  }
  CoUninitialize();
}

int WriterUnitTests(int& pass, int& fail) {
  g_wp = &pass;
  g_wf = &fail;
  DocxTests();
  WordStyleTests();
  RtfTests();
  SpellTests();
  return 0;
}
